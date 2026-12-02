> [!IMPORTANT]
> **To get all of this after updating the launcher:** press **UPDATE** on Home. It builds the game program again with this release's changes and brings your added fighters up to date. It takes a few minutes; for the added fighters, have Steam running with Tekken 7 installed (Tekken 8 for the Tekken 8 fighters).

Already have an earlier version? Its launcher offers this one: click **Update**, or download the file below again. On Windows, if an earlier launcher stays on its update bar, download the .exe below once by hand.

> [!IMPORTANT]
> **No game files are included.** You need your own **TEKKEN TAG TOURNAMENT 2 Wii U EDITION** (European release, update v16) as a `.wua` archive ([details](https://github.com/Petexy/Golden-Fist-Launcher#what-you-need)). The launcher builds the game program on your PC from it.

## Downloads

All three are Golden Fist Launcher {version}, built by GitHub Actions from this release's commit.

- **Golden_Fist_Launcher-x86_64.exe** (Windows 10/11, 64-bit): put it in a folder of yours (not Program Files) and double-click it. It isn't code-signed, so Windows may warn about an unknown publisher: click **More info**, then **Run anyway**. It tells you when a newer release is out and updates itself.
- **Golden_Fist_Launcher-x86_64.AppImage** (Linux, Steam Deck): make it executable and start it. It tells you when a newer release is out and updates itself.
- **Golden_Fist_Launcher-x86_64.tar.gz** (Linux): the same launcher as a folder, for systems where AppImages don't start (no FUSE). Unpack it and start `Golden_Fist_Launcher-x86_64/golden-fist-launcher`. It doesn't update itself.

{checksums}

To check a download, compare its SHA-256 with the table. On Linux, run `sha256sum Golden_Fist_Launcher-x86_64.AppImage`. On Windows, run `Get-FileHash Golden_Fist_Launcher-x86_64.exe` in PowerShell. If it differs, the file is damaged or not from this release: download it again.

## Requirements

- A processor with **AVX2** and **FMA** (Intel Haswell, AMD Excavator or newer) and a Vulkan 1.3 GPU.
- **Windows:** Windows 10 or 11, 64-bit, and internet for the first setup. Set Up Game needs about 30 GB of free space. Choose a game folder outside OneDrive, such as `C:\Games\TTT2`, or OneDrive will upload the whole game.
- **Linux, to open the launcher:** **glibc 2.39** and GCC 14's libstdc++ or newer, as in Ubuntu 24.04, Debian 13, Fedora 40 and newer, and rolling distributions such as Arch Linux, CachyOS and openSUSE Tumbleweed.
- **Linux, to build the game:** **Clang** (or GCC 15 or newer), **SDL 3.2 or newer**, **shaderc**, Vulkan, OpenSSL 3, zstd and zlib. The launcher shows the command that installs whatever is missing. Ubuntu 24.04 and Linux Mint 22 don't have SDL 3.2 yet. On **SteamOS, Bazzite and other image-based systems**, the compiler has to come from a distrobox or toolbox container.
- **To add fighters:** Steam running, with Tekken 7 installed for its fighters, or Tekken 8 for Reina, Azucena, Victor Chevalier, Miary Zo, Clive Rosfield and Azazel (Miary Zo and Clive only if you own their DLC); for Gon, your Tekken 3 (Europe) disc image. On Linux, add them from a launcher started outside any container, with gamescope and Python 3: Tekken 7 and 8 can't start inside one.

Everything else is in the [README](https://github.com/Petexy/Golden-Fist-Launcher#readme).
