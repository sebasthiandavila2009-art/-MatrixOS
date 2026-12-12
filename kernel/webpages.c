/*
 * MatrixOS built-in web pages
 *
 * The Web app opens pages stored in MatrixFS. These are the ones it
 * starts with, in /System/Web. They're only written when missing, so
 * you can edit them (or add your own .html files anywhere).
 */
#include "../include/matrixos.h"

static const char home[] =
"<title>MatrixOS Home</title>\n"
"<style>\n"
"body { font-family: Sora, sans-serif; }\n"
".wrap { max-width: 860px; margin: 0 auto; }\n"
".hero { text-align: center; padding: 34px 0 10px 0; }\n"
".hi { font-size: 40px; font-weight: 600; color: #EAF0FF; }\n"
".sub { font-size: 16px; color: #8A98B8; }\n"
".search { text-align: center; padding: 16px 0 24px 0; }\n"
".label { font-size: 13px; font-weight: 600; color: #8A98B8; padding: 18px 0 8px 2px; }\n"
".tiles { display: grid; grid-template-columns: repeat(3, 1fr); gap: 14px; }\n"
".tile { background: #16233F; border-radius: 16px; padding: 16px; }\n"
".name { font-size: 16px; font-weight: 600; color: #EAF0FF; }\n"
".what { font-size: 13px; color: #8A98B8; }\n"
".chips { display: flex; flex-wrap: wrap; gap: 10px; }\n"
".chip { background: #1B2A4A; border-radius: 18px; padding: 8px 14px; font-size: 14px; }\n"
".foot { font-size: 12px; color: #6F7E9E; text-align: center; padding: 28px 0 10px 0; }\n"
"a { color: #DCE6FF; }\n"
"</style>\n"
"<div class=\"wrap\">\n"
"<div class=\"hero\">\n"
"<svg width=\"56\" height=\"56\" viewBox=\"0 0 56 56\"><defs><linearGradient id=\"g\" x1=\"0\" y1=\"0\" x2=\"1\" y2=\"1\"><stop offset=\"0\" stop-color=\"#5B8CFF\"/><stop offset=\"1\" stop-color=\"#9B6BFF\"/></linearGradient></defs><rect width=\"56\" height=\"56\" rx=\"16\" fill=\"url(#g)\"/><path d=\"M14 40V16l14 14 14-14v24\" fill=\"none\" stroke=\"#fff\" stroke-width=\"5\" stroke-linecap=\"round\" stroke-linejoin=\"round\"/></svg>\n"
"<div class=\"hi\" id=\"hi\">Hello</div>\n"
"<div class=\"sub\">Search the web, or pick somewhere to go.</div>\n"
"</div>\n"
"<div class=\"search\"><form action=\"https://lite.duckduckgo.com/lite/\"><input name=\"q\" size=\"46\" placeholder=\"Search with DuckDuckGo\"> <input type=\"submit\" value=\"Search\"></form></div>\n"
"\n"
"<div class=\"label\">FAVORITES</div>\n"
"<div class=\"tiles\">\n"
"<div class=\"tile\"><a href=\"https://en.wikipedia.org/wiki/Special:Random\"><svg width=\"30\" height=\"30\" viewBox=\"0 0 30 30\"><circle cx=\"15\" cy=\"15\" r=\"15\" fill=\"#E8EDF7\"/><path d=\"M8 10l3.5 11L15 12l3.5 9L22 10\" fill=\"none\" stroke=\"#222\" stroke-width=\"2\" stroke-linejoin=\"round\"/></svg><div class=\"name\">Wikipedia</div></a><div class=\"what\">A random article</div></div>\n"
"<div class=\"tile\"><a href=\"https://text.npr.org/\"><svg width=\"30\" height=\"30\" viewBox=\"0 0 30 30\"><rect width=\"30\" height=\"30\" rx=\"8\" fill=\"#E5484D\"/><rect x=\"5\" y=\"9\" width=\"20\" height=\"3\" rx=\"1.5\" fill=\"#fff\"/><rect x=\"5\" y=\"14\" width=\"20\" height=\"3\" rx=\"1.5\" fill=\"#fff\"/><rect x=\"5\" y=\"19\" width=\"13\" height=\"3\" rx=\"1.5\" fill=\"#fff\"/></svg><div class=\"name\">NPR text</div></a><div class=\"what\">News, made simple</div></div>\n"
"<div class=\"tile\"><a href=\"https://lite.cnn.com/\"><svg width=\"30\" height=\"30\" viewBox=\"0 0 30 30\"><rect width=\"30\" height=\"30\" rx=\"8\" fill=\"#CC2B2B\"/><circle cx=\"15\" cy=\"15\" r=\"7\" fill=\"none\" stroke=\"#fff\" stroke-width=\"3\"/></svg><div class=\"name\">CNN lite</div></a><div class=\"what\">More news</div></div>\n"
"<div class=\"tile\"><a href=\"https://news.ycombinator.com/\"><svg width=\"30\" height=\"30\" viewBox=\"0 0 30 30\"><rect width=\"30\" height=\"30\" rx=\"8\" fill=\"#FF7A1A\"/><path d=\"M10 8l5 8 5-8M15 16v7\" fill=\"none\" stroke=\"#fff\" stroke-width=\"3\" stroke-linecap=\"round\"/></svg><div class=\"name\">Hacker News</div></a><div class=\"what\">Tech news</div></div>\n"
"<div class=\"tile\"><a href=\"http://frogfind.com/\"><svg width=\"30\" height=\"30\" viewBox=\"0 0 30 30\"><rect width=\"30\" height=\"30\" rx=\"8\" fill=\"#2FB463\"/><circle cx=\"13\" cy=\"13\" r=\"6\" fill=\"none\" stroke=\"#fff\" stroke-width=\"3\"/><path d=\"M17.5 17.5L23 23\" stroke=\"#fff\" stroke-width=\"3\" stroke-linecap=\"round\"/></svg><div class=\"name\">FrogFind</div></a><div class=\"what\">Any site, simplified</div></div>\n"
"<div class=\"tile\"><a href=\"http://info.cern.ch/hypertext/WWW/TheProject.html\"><svg width=\"30\" height=\"30\" viewBox=\"0 0 30 30\"><rect width=\"30\" height=\"30\" rx=\"8\" fill=\"#3B6FE0\"/><circle cx=\"15\" cy=\"15\" r=\"8\" fill=\"none\" stroke=\"#fff\" stroke-width=\"2.5\"/><path d=\"M7 15h16M15 7c-4 4-4 12 0 16M15 7c4 4 4 12 0 16\" fill=\"none\" stroke=\"#fff\" stroke-width=\"2\"/></svg><div class=\"name\">The first website</div></a><div class=\"what\">From 1991</div></div>\n"
"</div>\n"
"\n"
"<div class=\"label\">START HERE</div>\n"
"<div class=\"chips\">\n"
"<div class=\"chip\"><a href=\"apps.html\">Your apps</a></div>\n"
"<div class=\"chip\"><a href=\"terminal.html\">Terminal commands</a></div>\n"
"<div class=\"chip\"><a href=\"make.html\">Make your own page</a></div>\n"
"<div class=\"chip\"><a href=\"matrix:bookmarks\">Bookmarks</a></div>\n"
"<div class=\"chip\"><a href=\"matrix:history\">History</a></div>\n"
"<div class=\"chip\"><a href=\"matrix:downloads\">Downloads</a></div>\n"
"<div class=\"chip\"><a href=\"about.html\">About MatrixOS</a></div>\n"
"</div>\n"
"\n"
"<div class=\"foot\">Ctrl+T new tab  /  Ctrl+W close tab  /  Type in the address bar to search  /  The lock shows if a site is secure</div>\n"
"</div>\n"
"<script>\n"
"var h = new Date().getHours();\n"
"document.getElementById('hi').textContent = h < 5 ? 'Good night' : h < 12 ? 'Good morning' : h < 18 ? 'Good afternoon' : 'Good evening';\n"
"</script>\n";

static const char apps[] =
"<title>Your apps</title>\n"
"<h1>Your apps</h1>\n"
"<h3>Files</h3><p>Browse folders, make new files and folders, and edit text files.</p>\n"
"<h3>Terminal</h3><p>Type commands to work with files and the system. See <a href=\"terminal.html\">Terminal commands</a>.</p>\n"
"<h3>Settings</h3><p>Wallpaper, Blue / Dark / Light mode, screen resolution, sound, your account and more.</p>\n"
"<h3>Calculator</h3><p>Add, subtract, multiply and divide. You can type with the keyboard too.</p>\n"
"<h3>Clock</h3><p>The time and date, a stopwatch with laps, and a timer that rings when it's done.</p>\n"
"<h3>Photos</h3><p>Your pictures (PNG, JPEG, GIF and BMP) from Documents, Downloads and Pictures, "
"plus the wallpapers, which you can set as your desktop.</p>\n"
"<h3>Music</h3><p>Your MP3 and WAV files (from Music, Downloads and Documents), and classic tunes.</p>\n"
"<h3>Notes</h3><p>Quick notes that save by themselves. They're kept in <code>/Documents/Notes</code>.</p>\n"
"<h3>Web</h3><p>This app! Websites in tabs, bookmarks, history and downloads, search, and HTML pages from the disk.</p>\n"
"<h3>Snake</h3><p>Eat the apples, don't hit the walls. Arrows to steer, Space to pause.</p>\n"
"<h3>Windows</h3><p>Drag a window to the left or right edge to fill half the screen, or to the top to fill it all. "
"Alt+Tab switches between windows.</p>\n"
"<p><a href=\"home.html\">Back to the start page</a></p>\n";

static const char terminal[] =
"<title>Terminal commands</title>\n"
"<h1>Terminal commands</h1>\n"
"<p>Type <code>help</code> to see them all. Tab finishes names; Up and Down bring back commands.</p>\n"
"<h2>Files</h2>\n"
"<ul>\n"
"<li><code>ls</code>, <code>tree</code>, <code>find NAME</code> - what's where</li>\n"
"<li><code>cd Documents/Work</code> - go into a folder (<code>cd ..</code> goes back up)</li>\n"
"<li><code>cat FILE</code>, <code>head FILE</code>, <code>wc FILE</code>, <code>grep WORD FILE</code></li>\n"
"<li><code>cp FROM TO</code>, <code>mv FROM TO</code>, <code>rm NAME</code>, <code>mkdir FOLDER</code></li>\n"
"<li><code>echo hello &gt; file.txt</code> - save text into a file (<code>&gt;&gt;</code> adds a line)</li>\n"
"</ul>\n"
"<h2>System and more</h2>\n"
"<ul>\n"
"<li><code>mem</code>, <code>disk</code>, <code>date</code>, <code>uptime</code>, <code>ps</code>, <code>kill NAME</code></li>\n"
"<li><code>download URL</code> - save a file from the internet into /Downloads</li>\n"
"<li><code>play song.mp3</code>, <code>calc 2 * (3 + 4)</code>, <code>wallpaper red</code></li>\n"
"<li><code>apps</code> and <code>run NAME</code> - start an app</li>\n"
"</ul>\n"
"<p><a href=\"home.html\">Back to the start page</a></p>\n";

static const char make[] =
"<title>Make your own page</title>\n"
"<h1>Make your own page</h1>\n"
"<p>Open <b>Files</b>, make a new file called <code>mypage.html</code> in Documents, and type:</p>\n"
"<pre>&lt;h1&gt;Hello!&lt;/h1&gt;\n"
"&lt;p&gt;This is my first page.&lt;/p&gt;\n"
"&lt;a href=\"/System/Web/home.html\"&gt;Go home&lt;/a&gt;</pre>\n"
"<p>Save it, then type <code>/Documents/mypage.html</code> in the Web app's address bar.</p>\n"
"<h2>Tags the Web app understands</h2>\n"
"<ul>\n"
"<li><code>&lt;h1&gt;</code> <code>&lt;h2&gt;</code> <code>&lt;h3&gt;</code> - headings</li>\n"
"<li><code>&lt;p&gt;</code> and <code>&lt;br&gt;</code> - paragraphs and line breaks</li>\n"
"<li><code>&lt;b&gt;</code> and <code>&lt;i&gt;</code> - bold and highlighted text</li>\n"
"<li><code>&lt;a href=\"...\"&gt;</code> - links to other pages</li>\n"
"<li><code>&lt;ul&gt;</code> / <code>&lt;ol&gt;</code> with <code>&lt;li&gt;</code> - lists</li>\n"
"<li><code>&lt;pre&gt;</code> and <code>&lt;code&gt;</code> - code</li>\n"
"<li><code>&lt;hr&gt;</code> - a dividing line</li>\n"
"</ul>\n"
"<p><a href=\"home.html\">Back to the start page</a></p>\n";

static const char about[] =
"<title>About MatrixOS</title>\n"
"<h1>About MatrixOS</h1>\n"
"<p><b>MatrixOS</b> is an independent operating system by MatrixOS Co., written from scratch.</p>\n"
"<ul>\n"
"<li>Boots from its own bootloader on a PC (or QEMU)</li>\n"
"<li>Its own graphics driver, window manager, fonts and icons</li>\n"
"<li>Its own internet stack: network card driver, TCP/IP, DNS, HTTP and TLS 1.3 encryption</li>\n"
"<li>Sound through a Sound Blaster 16 or the PC speaker</li>\n"
"<li>MatrixFS 2: folders inside folders, files up to 4MB</li>\n"
"<li>Apps run as separate, protected programs</li>\n"
"</ul>\n"
"<p><a href=\"home.html\">Back to the start page</a></p>\n";

static const struct { const char *name, *text; } pages[] = {
    { "home.html", home }, { "apps.html", apps }, { "terminal.html", terminal },
    { "make.html", make }, { "about.html", about },
};

void webpages_install(void)
{
    int system = matrixfs_resolve(FS_ROOT, "/System");

    if (system < 0)
        return;

    int web = matrixfs_find(system, "Web");

    if (web < 0)
        web = matrixfs_create_directory(system, "Web");

    if (web < 0)
        return;

    for (unsigned int i = 0; i < sizeof(pages) / sizeof(pages[0]); i++)
    {
        int file = matrixfs_find(web, pages[i].name);

        if (file < 0)
        {
            matrixfs_create_file(web, pages[i].name, pages[i].text);
            continue;
        }

        /* Update our own older version of the page (same first line), but
           leave pages you rewrote alone. */
        const char *old = matrixfs_read(file);
        int same_title = 1, k = 0;

        for (; pages[i].text[k] && pages[i].text[k] != '\n'; k++)
            if (old[k] != pages[i].text[k])
                same_title = 0;

        int same_text = 1;
        for (int j = 0; same_text && (old[j] || pages[i].text[j]); j++)
            if (old[j] != pages[i].text[j])
                same_text = 0;

        if (same_title && !same_text)
            matrixfs_write(file, pages[i].text);
    }
}
