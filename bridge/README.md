# MatrixOS Bridge

Real Chrome for MatrixOS Web. MatrixOS's own browser can't run modern sites
(YouTube, Spotify, Google apps...: they need JavaScript, video streaming and
copy protection). The bridge runs Google Chrome on your PC, out of sight, and
MatrixOS Web shows it: your clicks, typing and scrolling go to Chrome, and a
picture of the page comes back several times a second. Sound plays on your
PC's speakers.

1. Double-click `setup.bat` once (installs Python if needed, and Playwright).
2. Double-click `start-bridge.bat` and leave its window open.
3. Start MatrixOS in QEMU and open Web. The address bar shows **Chrome** when
   the bridge is being used. Without the bridge (or on a real PC from a USB
   stick), Web uses its own simpler engine.

Logins (YouTube, Spotify...) are kept in `bridge/profile`. If Google Chrome is
installed it's used, which Spotify needs (its songs are copy-protected);
otherwise Edge, then Playwright's Chromium.

MatrixOS reaches your PC at `10.0.2.2` (QEMU's address for the PC). The bridge
only listens on `127.0.0.1:8765`, so nothing else on your network can use it.
