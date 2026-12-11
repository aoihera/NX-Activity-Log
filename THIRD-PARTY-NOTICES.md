# Third-party and upstream notices

## NX-Activity-Log

Original application: tallbl0nde and contributors. The user supplied the NX-Activity-Log patched source archive. Its MIT license is included as `LICENSE`. The application icon and retained forwarder originate from that supplied tree. The new UI follows its layout and behavior.

Upstream identified in the supplied README: https://github.com/zdm65477730/NX-Activity-Log/

## Profile-page forwarder / nx-hbloader

The `Forwarder/` directory is intentionally retained from the supplied activity-log archive, not presented as a new implementation. It is a modified nx-hbloader by switchbrew and contributors. Its license is included at `Forwarder/LICENSE.md`.

Changes in this rewrite are limited to build robustness and NPDM configuration field modernization; the existing target path and loader design are retained.

## Patches-and-Cheats-NX reference

The user-supplied `patches-and-cheats-nx-main.zip` was used as a reference for a lightweight framebuffer UI. The software canvas and small streaming JSON reader in `src/ui/canvas.*` and `src/core/json.*` were adapted from that archive. The JSON reader was extended with streamed array iteration, exact integer-token preservation and stricter completion/number validation. The font renderer is a new, smaller shared-font implementation using stb_truetype.

No separate license file was present in the supplied reference archive. This attribution is not a claim to change the reference author's licensing or grant additional redistribution rights.

## stb_image and stb_truetype

The two headers in `third_party/` were supplied with the reference application. Their complete dual MIT/public-domain licensing text and credits remain inside the headers. No separately installed image or font library is linked.

https://github.com/nothings/stb

## Translations

The language JSON resources were retrieved from the translation repository named by the original source's submodule configuration:

https://github.com/zdm65477730/NX-Activity-Log-Translations/

Credit remains with the original translation contributors. The repository did not provide a separate license file in the retrieved checkout; retaining these resources does not alter their licensing.

## libnx and devkitPro

Built with libnx (switchbrew contributors) and the devkitPro devkitA64 / switch-tools toolchain. These are build/runtime dependencies, not code claimed as part of this application's new implementation. No proprietary Nintendo font data or firmware is bundled in the NRO or source package. The application requests shared fonts on the console.

https://github.com/switchbrew/libnx
https://devkitpro.org/
