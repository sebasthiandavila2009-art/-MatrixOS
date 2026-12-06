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
"<h1>Welcome to the MatrixOS Web</h1>\n"
"<p>This is the <b>Web</b> app. It shows pages written in HTML, the language websites are made of. "
"These pages live on your MatrixBook's disk, in the folder <code>/System/Web</code>.</p>\n"
"<form action=\"https://www.google.com/search\">"
"<input name=\"q\" size=\"50\" placeholder=\"Search Google\"> <input type=\"submit\" value=\"Search\">"
"</form>\n"
"<h2>Start here</h2>\n"
"<ul>\n"
"<li><a href=\"apps.html\">Your apps</a> - what each app does</li>\n"
"<li><a href=\"terminal.html\">Terminal commands</a> - a quick reference</li>\n"
"<li><a href=\"make.html\">Make your own page</a> - write HTML in Files and open it here</li>\n"
"<li><a href=\"about.html\">About MatrixOS</a></li>\n"
"</ul>\n"
"<h2>On the internet</h2>\n"
"<ul>\n"
"<li><a href=\"https://www.google.com/\">Google</a> - or just type words in the address bar to search</li>\n"
"<li><a href=\"https://en.wikipedia.org/wiki/Special:Random\">Wikipedia</a> - a random article</li>\n"
"<li><a href=\"https://text.npr.org/\">NPR text</a> and <a href=\"https://lite.cnn.com/\">CNN lite</a> - news, made simple</li>\n"
"<li><a href=\"http://info.cern.ch/hypertext/WWW/TheProject.html\">The first website ever</a> (1991)</li>\n"
"<li><a href=\"http://frogfind.com/\">FrogFind</a> - opens any site as a simple page</li>\n"
"</ul>\n"
"<hr>\n"
"<p>Type an address (like <code>wikipedia.org</code>), a page on this computer (like "
"<code>/Documents/page.html</code>), or some words to search Google.</p>\n"
"<p><i>Secure (https) sites are encrypted, and MatrixOS checks their certificates to make sure "
"they're the real site. Pages show their text, pictures and forms, without styles or JavaScript.</i></p>\n";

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
"<h3>Music</h3><p>Play classic tunes through the speakers.</p>\n"
"<h3>Notes</h3><p>Quick notes that save by themselves. They're kept in <code>/Documents/Notes</code>.</p>\n"
"<h3>Web</h3><p>This app! Open websites (including secure https ones), search Google, and open HTML pages from the disk.</p>\n"
"<p><a href=\"home.html\">Back to the start page</a></p>\n";

static const char terminal[] =
"<title>Terminal commands</title>\n"
"<h1>Terminal commands</h1>\n"
"<h2>Files</h2>\n"
"<ul>\n"
"<li><code>ls</code> - list a folder</li>\n"
"<li><code>cd Documents/Work</code> - go into a folder (<code>cd ..</code> goes back up)</li>\n"
"<li><code>pwd</code> - where am I?</li>\n"
"<li><code>cat FILE</code> - show a file</li>\n"
"<li><code>write FILE TEXT</code> - save text into a file</li>\n"
"<li><code>touch FILE</code>, <code>mkdir FOLDER</code>, <code>rm NAME</code></li>\n"
"</ul>\n"
"<h2>System</h2>\n"
"<ul>\n"
"<li><code>mem</code>, <code>disk</code>, <code>date</code>, <code>uptime</code>, <code>whoami</code></li>\n"
"<li><code>wallpaper red</code> - change the wallpaper</li>\n"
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
