# Velora Bar — Material 3 Expressive Desktop Shell for Windows 11

**Velora Bar** is a standalone native C++20 / Direct2D / DirectComposition / Rust desktop bar and shell designed exclusively around **Google Material 3 Expressive** (`https://m3.material.io/`), prepared for commercial Microsoft Store distribution.

## Design & Motion Fidelity
- **Zero One UI / Legacy Styles**: All One UI 8.5 / 9.0 / 9.5 / Fluid UI skins and version pickers have been removed; Material 3 Expressive is the sole design language.
- **Official M3 Expressive Spring Physics** (`src/ui/Motion.h`, `src/ui/M3Expressive.h`):
  - Fast Spatial (`damping: 0.6`, `stiffness: 800`) for switches, chips, buttons, and shape morphs
  - Default Spatial (`damping: 0.8`, `stiffness: 380`) for panels, sheets, floating toolbar, and quick settings
  - Slow Spatial (`damping: 0.8`, `stiffness: 200`) for full-surface layout transitions
  - Fast/Default/Slow Effects (`damping: 1.0`, `stiffness: 3800 / 1600 / 800`) for opacity and tonal color transitions
- **Expressive Shape Scale & Morphing**: `LargeIncreased (20dp)`, `ExtraLarge (28dp)`, `ExtraLargeIncreased (32dp)`, `Full` pill-to-rounded-square active morphing across Quick Settings tiles, segmented chips, buttons, and floating toolbar.
- **Dynamic Tonal Palette (Light & Dark)**: Full `surface`, `surfaceContainerLowest`..`surfaceContainerHighest`, `primaryContainer`, `secondaryContainer`, `tertiaryContainer`, `outlineVariant` roles seeded automatically from the desktop wallpaper or 6 expressive seed presets.
- **Authentic M3E Controls**: Expressive switches with animated checkmark inside thumb, thick active-pill sliders with handle gap & stop dot, and high-contrast tonal containers.

## Microsoft Store Preparation
- Custom multi-resolution `assets/VeloraBar.ico` (16–256px) and Store PNG assets (`StoreLogo.png`, `Square44x44Logo.png`, `Square150x150Logo.png`, `Square310x310Logo.png`, `Wide310x150Logo.png`).
- Independent user data folder (`%LOCALAPPDATA%\VeloraBar\Data`) and process identity (`Local\VeloraBar.Desktop`).
- Before publishing to Microsoft Partner Center, replace `Name`, `Publisher`, and `PublisherDisplayName` in `packaging/Package.appxmanifest` with your reserved Store app identity and run `packaging/Build-StorePackage.ps1`.

## Build
```powershell
powershell -ExecutionPolicy Bypass -File ./velora-bar/Build-VeloraBar.ps1 -Version 1.0.0
powershell -ExecutionPolicy Bypass -File ./velora-bar/packaging/Build-StorePackage.ps1 -Version 1.0.0
```
