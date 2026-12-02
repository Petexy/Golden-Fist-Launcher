> [!IMPORTANT]
> **To get all of this after updating the launcher:**
> 1. If you have added fighters, start Steam first and close Tekken 7 and Tekken 8 (keep Tekken 7 installed for its fighters, Tekken 8 for its).
> 2. On **Home**, the big button is now **UPDATE**. Click it once. It builds the game program again with this release's changes (a few minutes; Play is back after that), then updates every added fighter: they all show **Update ready**. While UPDATE is selected, the right side lists its parts in order, and any fighter it leaves for later, with the reason.
> 3. A fighter left for later (for example because Steam was closed) keeps **Update ready** on **Fighters**: click **Update All** there once it can run.

Already have 0.8.0 or older? Click **Update** on the launcher's notice of the new version (or its header's update button), or download the file below again. An updated file keeps its old name (Ultimate_Launcher-x86_64…). Golden Fist Launcher {version} then opens on Home with **UPDATE**, as above. On Windows, if an earlier launcher stays on its update bar, download the .exe below once by hand.

> [!IMPORTANT]
> **No game files are included.** You need your own **TEKKEN TAG TOURNAMENT 2 Wii U EDITION** (the European release, with update v16) as a `.wua` archive ([details](https://github.com/Petexy/Golden-Fist-Launcher#what-you-need)). The launcher builds the game program on your PC from it.

## Downloads

- **Golden_Fist_Launcher-x86_64.exe** (Windows 10/11, 64-bit): put it in a folder of yours (not Program Files) and double-click it. It isn't code-signed, so Windows may warn about an unknown publisher: click **More info**, then **Run anyway**. Its first start gets the launcher ready (about 30 MB, only once). It tells you when a newer release is out and updates itself.
- **Golden_Fist_Launcher-x86_64.AppImage** (Linux, Steam Deck): make it executable and start it. It tells you when a newer release is out and updates itself.
- **Golden_Fist_Launcher-x86_64.tar.gz** (Linux): the same launcher as a folder, for systems where AppImages don't start (no FUSE). Unpack it and start `Golden_Fist_Launcher-x86_64/golden-fist-launcher`. It doesn't update itself.

{checksums}

To check a download, compare its SHA-256 with the table. On Linux, run `sha256sum Golden_Fist_Launcher-x86_64.AppImage`. On Windows, run `Get-FileHash Golden_Fist_Launcher-x86_64.exe` in PowerShell. If it differs, the file is damaged or not from this release: download it again.

## Requirements

- A processor with **AVX2** and **FMA** (Intel Haswell, AMD Excavator or newer) and a Vulkan 1.3 GPU.
- **Windows:** Windows 10 or 11, 64-bit, and internet for the first setup. Set Up Game needs about 30 GB of free space. Choose a game folder outside OneDrive, with only plain letters in its path, such as `C:\Games\TTT2`; in OneDrive, the whole game would be uploaded.
- **Linux, to open the launcher:** **glibc 2.39** or newer, as in Ubuntu 24.04, Debian 13, Fedora 40 and newer, Arch Linux, CachyOS, openSUSE Tumbleweed and other rolling distributions. GTK is no longer needed: the launcher has everything else built in.
- **Linux, to build the game:** **Clang** (or GCC 15 or newer), **SDL 3.2 or newer** and **shaderc**, with the Vulkan, OpenSSL 3, zstd and zlib libraries, and about 16 GB for the game (plus 3 GB while it builds). The launcher shows the command that installs whatever is missing. Ubuntu 24.04 and Linux Mint 22 don't have SDL 3.2 yet. On **SteamOS, Bazzite and other image-based systems**, the compiler has to come from a distrobox or toolbox container.
- **To add Tekken 7 and Tekken 8 fighters:** Steam running, with Tekken 7 installed for its fighters, or Tekken 8 for Reina, Azucena, Miary Zo, Victor Chevalier, Clive Rosfield and Azazel. DLC fighters are added only if your Steam account owns them. On Linux you also need gamescope and Python 3, and a launcher started outside any container, because Tekken 7 and 8 can't start inside one.
- **For Gon:** your own Tekken 3 disc image (PlayStation, European release), no Steam; optionally, a decrypted image of his 3DS game. On Linux you also need Python 3.

Everything else is in the [README](https://github.com/Petexy/Golden-Fist-Launcher#readme).
