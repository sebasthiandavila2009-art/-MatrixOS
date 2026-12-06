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
"<style>.box{background:#16233F;color:#E6ECF8} .tip{color:#8A98B8}</style>\n"
"<h1>Welcome to the MatrixOS Web</h1>\n"
"<form action=\"https://lite.duckduckgo.com/lite/\">"
"<input name=\"q\" size=\"50\" placeholder=\"Search the web\"> <input type=\"submit\" value=\"Search\">"
"</form>\n"
"<p class=\"tip\">Or type words in the address bar to search (DuckDuckGo). "
"Ctrl+T opens a new tab, Ctrl+W closes it, Ctrl+Tab switches. The star keeps a page in your bookmarks.</p>\n"
"<h2>Start here</h2>\n"
"<ul>\n"
"<li><a href=\"apps.html\">Your apps</a> - what each app does</li>\n"
"<li><a href=\"terminal.html\">Terminal commands</a> - a quick reference</li>\n"
"<li><a href=\"make.html\">Make your own page</a> - write HTML in Files and open it here</li>\n"
"<li><a href=\"matrix:bookmarks\">Bookmarks</a>, <a href=\"matrix:history\">History</a> and "
"<a href=\"matrix:downloads\">Downloads</a></li>\n"
"<li><a href=\"about.html\">About MatrixOS</a></li>\n"
"</ul>\n"
"<h2>On the internet</h2>\n"
"<table width=\"100%\"><tr>"
"<td><a href=\"https://en.wikipedia.org/wiki/Special:Random\">Wikipedia</a><br><span class=\"tip\">a random article</span></td>"
"<td><a href=\"https://text.npr.org/\">NPR text</a><br><span class=\"tip\">news, made simple</span></td>"
"<td><a href=\"https://lite.cnn.com/\">CNN lite</a><br><span class=\"tip\">more news</span></td></tr><tr>"
"<td><a href=\"https://news.ycombinator.com/\">Hacker News</a><br><span class=\"tip\">tech news</span></td>"
"<td><a href=\"http://info.cern.ch/hypertext/WWW/TheProject.html\">The first website</a><br><span class=\"tip\">from 1991</span></td>"
"<td><a href=\"http://frogfind.com/\">FrogFind</a><br><span class=\"tip\">any site, simplified</span></td>"
"</tr></table>\n"
"<hr>\n"
"<p class=\"tip\"><i>Secure (https) sites are encrypted, and MatrixOS checks their certificates to make sure "
"they're the real site. Pages show their text, pictures, forms, tables and simple styles (no JavaScript). "
"Files you download go to /Downloads.</i></p>\n";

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
