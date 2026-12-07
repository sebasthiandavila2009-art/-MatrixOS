"""
MatrixOS Bridge: real Chrome for MatrixOS Web.

MatrixOS's own browser can't run modern sites (they need JavaScript, video
streaming, copy protection...). This program runs Google Chrome (or
Chromium) on your PC, off-screen, and lets MatrixOS Web drive it: Web sends
clicks, typing and scrolling, and gets back a picture of the page. Sound
plays on your PC's speakers.

MatrixOS (in QEMU) reaches your PC at 10.0.2.2, so this listens on port
8765 of your PC (only for this PC: 127.0.0.1).

    py matrix_bridge.py            (or double-click start-bridge.bat)

Needs: Python 3 and Playwright (setup.bat installs both). If Google Chrome is
installed it's used (Spotify needs it); otherwise Playwright's Chromium.

Protocol (plain HTTP, so MatrixOS's network code can talk to it):
    GET  /hello                  -> "MATRIXBRIDGE 1"
    POST /frame?tab=N            body: commands, one per line (see run()),
                                 -> "MXF1\\n" url "\\n" title "\\n" flags "\\n" action "\\n"
                                    then a JPEG of the page
    GET  /start                  the MatrixOS start page (search, sites, weather, news)
    GET  /app/NAME               asks MatrixOS to open one of its apps
"""
import os
import sys
import time
import urllib.parse
from http.server import HTTPServer, BaseHTTPRequestHandler

from playwright.sync_api import sync_playwright

PORT = 8765
HERE = os.path.dirname(os.path.abspath(__file__))
START = 'http://127.0.0.1:%d/start' % PORT
SEARCH = 'https://duckduckgo.com/?q='

pw = None
context = None
tabs = {}           # MatrixOS tab id -> Playwright page
front = None        # the page Chrome is showing (only that one paints)
popups = []         # pages a site opened by itself (they go into the tab instead)
size = (960, 540)
action = {}         # tab id -> something for MatrixOS to do ("open Files")


def log(*args):
    print(time.strftime('%H:%M:%S'), *args, flush=True)


def start_browser():
    global pw, context
    pw = sync_playwright().start()
    profile = os.path.join(HERE, 'profile')     # logins are kept here
    args = ['--window-position=-3000,-3000', '--window-size=1280,800',
            '--autoplay-policy=no-user-gesture-required', '--disable-features=Translate']
    for channel in ('chrome', 'msedge', None):
        try:
            context = pw.chromium.launch_persistent_context(
                profile, channel=channel, headless=False, args=args,
                viewport={'width': size[0], 'height': size[1]}, ignore_https_errors=False)
            log('Using', channel or 'Playwright Chromium')
            break
        except Exception as e:
            log('Could not start', channel or 'Chromium', '-', str(e).splitlines()[0])
    if context is None:
        sys.exit('No Chrome / Edge / Chromium could be started. Run setup.bat first.')
    context.on('page', lambda p: popups.append(p))

    # The start page and the "open an app" links are answered right here (the
    # web server below is busy while Chrome loads them, so it can't).
    def start_page(route):
        with open(os.path.join(HERE, 'start.html'), 'rb') as f:
            route.fulfill(status=200, content_type='text/html; charset=utf-8', body=f.read())
    context.route('http://127.0.0.1:%d/start*' % PORT, start_page)
    context.route('http://127.0.0.1:%d/app/*' % PORT,
                  lambda route: route.fulfill(status=200, content_type='text/html', body='<title>Opening</title>'))
    first = context.pages[0] if context.pages else context.new_page()
    if first in popups:
        popups.remove(first)
    tabs[1] = first          # MatrixOS Web's first tab is 1
    first.goto(START)


def page_for(tab):
    global front
    page = tabs.get(tab)
    if page is None or page.is_closed():
        page = context.new_page()
        if page in popups:
            popups.remove(page)
        page.set_viewport_size({'width': size[0], 'height': size[1]})
        tabs[tab] = page
        try:
            page.goto(START, wait_until='commit', timeout=8000)
        except Exception:
            pass
    if front is not page:
        try:
            page.bring_to_front()
        except Exception:
            pass
        front = page
    return page


def address_for(text):
    """What was typed: an address, or words to search for."""
    text = text.strip()
    if not text or text in ('home', 'start'):
        return START
    if text.startswith(('http://', 'https://', 'about:', 'chrome:', 'file:')):
        return text
    if ' ' not in text and '.' in text:
        return 'https://' + text
    return SEARCH + urllib.parse.quote_plus(text)


KEYS = {'enter': 'Enter', 'backspace': 'Backspace', 'tab': 'Tab', 'escape': 'Escape',
        'up': 'ArrowUp', 'down': 'ArrowDown', 'left': 'ArrowLeft', 'right': 'ArrowRight',
        'delete': 'Delete', 'home': 'Home', 'end': 'End', 'pageup': 'PageUp',
        'pagedown': 'PageDown', 'selectall': 'Control+A', 'copy': 'Control+C',
        'paste': 'Control+V', 'cut': 'Control+X', 'undo': 'Control+Z', 'space': ' '}


def run(page, tab, line):
    """One command from MatrixOS."""
    global size
    cmd, _, rest = line.partition(' ')
    parts = rest.split(' ')
    wait = 0.0
    try:
        if cmd == 'size':
            w, h = max(320, int(parts[0])), max(200, int(parts[1]))
            if (w, h) != size:
                size = (w, h)
                for p in tabs.values():
                    if not p.is_closed():
                        p.set_viewport_size({'width': w, 'height': h})
        elif cmd == 'nav':
            page.goto(address_for(rest), wait_until='commit', timeout=15000)
            wait = 0.6
        elif cmd == 'click':
            page.mouse.click(int(parts[0]), int(parts[1]))
            wait = 0.25
        elif cmd == 'dbl':
            page.mouse.dblclick(int(parts[0]), int(parts[1]))
            wait = 0.2
        elif cmd == 'move':
            page.mouse.move(int(parts[0]), int(parts[1]))
        elif cmd == 'wheel':
            page.mouse.wheel(0, int(parts[0]))
            wait = 0.12
        elif cmd == 'text':
            page.keyboard.type(urllib.parse.unquote(rest))
            wait = 0.05
        elif cmd == 'key':
            page.keyboard.press(KEYS.get(rest.lower(), rest))
            wait = 0.15
        elif cmd == 'back':
            page.go_back(wait_until='commit', timeout=8000)
            wait = 0.4
        elif cmd == 'forward':
            page.go_forward(wait_until='commit', timeout=8000)
            wait = 0.4
        elif cmd == 'reload':
            page.reload(wait_until='commit', timeout=15000)
            wait = 0.5
        elif cmd == 'close':
            page.close()
            tabs.pop(tab, None)
    except Exception as e:
        log('Command', cmd, 'failed:', str(e).splitlines()[0])
    return wait


def take_popups(page):
    """A site opened a new window (target=_blank): show it in this tab instead."""
    while popups:
        p = popups.pop()
        if p in tabs.values():
            continue
        try:
            p.wait_for_load_state('commit', timeout=3000)
            url = p.url
            p.close()
            if url and url != 'about:blank':
                page.goto(url, wait_until='commit', timeout=15000)
        except Exception:
            pass


def frame(tab, body):
    page = page_for(tab)
    wait = 0.0
    for line in body.splitlines():
        if line.strip():
            wait = max(wait, run(page, tab, line.strip()))
    if page.is_closed():
        return b'MXF1\n\n\n0\n\n'
    take_popups(page)
    if wait:
        time.sleep(wait)

    url = page.url
    try:
        title = page.title()
    except Exception:
        title = ''
    act = ''
    if url.startswith('http://127.0.0.1:%d/app/' % PORT):
        act = 'open ' + urllib.parse.unquote(url.rsplit('/', 1)[1])
        try:
            page.go_back(wait_until='commit', timeout=5000)
            url = page.url
        except Exception:
            pass
    shown = '' if url.startswith(START) else url

    try:
        loading = page.evaluate('document.readyState') != 'complete'
    except Exception:
        loading = True
    try:
        jpeg = page.screenshot(type='jpeg', quality=62, timeout=6000)
    except Exception as e:
        log('Screenshot failed:', str(e).splitlines()[0])
        jpeg = b''
    head = 'MXF1\n%s\n%s\n%d\n%s\n' % (shown, title.replace('\n', ' '), 1 if loading else 0, act)
    return head.encode('utf-8', 'replace') + jpeg


class Handler(BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.0'

    def send(self, code, kind, data):
        self.send_response(code)
        self.send_header('Content-Type', kind)
        self.send_header('Content-Length', str(len(data)))
        self.send_header('Cache-Control', 'no-store')
        self.end_headers()
        self.wfile.write(data)

    def do_GET(self):
        url = urllib.parse.urlparse(self.path)
        if url.path == '/hello':
            self.send(200, 'text/plain', b'MATRIXBRIDGE 1')
        elif url.path == '/start':
            with open(os.path.join(HERE, 'start.html'), 'rb') as f:
                self.send(200, 'text/html; charset=utf-8', f.read())
        elif url.path.startswith('/app/'):
            self.send(200, 'text/html', b'<title>Opening...</title>')
        elif url.path == '/frame':
            self.do_POST()
        else:
            self.send(404, 'text/plain', b'Not here')

    def do_POST(self):
        url = urllib.parse.urlparse(self.path)
        length = int(self.headers.get('Content-Length') or 0)
        body = self.rfile.read(length).decode('utf-8', 'replace') if length else ''
        if url.path != '/frame':
            self.send(404, 'text/plain', b'Not here')
            return
        q = urllib.parse.parse_qs(url.query)
        tab = int(q.get('tab', ['0'])[0])
        self.send(200, 'application/x-matrix-frame', frame(tab, body))

    def log_message(self, *args):
        pass


def main():
    log('Starting Chrome...')
    start_browser()
    server = HTTPServer(('127.0.0.1', PORT), Handler)
    log('MatrixOS Bridge is ready. Open Web in MatrixOS (leave this window open).')
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        context.close()
        pw.stop()


if __name__ == '__main__':
    main()
