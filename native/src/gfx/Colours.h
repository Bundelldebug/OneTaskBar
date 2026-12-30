#pragma once
#include <d2d1_1.h>
#include <cstdint>

// Every colour the app draws with that is not computed (from a cover, an icon, the wallpaper or the chosen glow) and not
// a row of a table of its own (activity::Colour, the widget catalogue). They are the design's own values, so they are
// fixed; each stands here once, as 0xRRGGBB, and the place that draws says how much of it shows.
// native/tools/Test-Colours.ps1 finds a colour written anywhere else.
namespace otb::colour {

// The two ends.
inline constexpr std::uint32_t kWhite = 0xFFFFFF;
inline constexpr std::uint32_t kBlack = 0x000000;

// Inks: words and glyphs.
inline constexpr std::uint32_t kControlWhite = 0xF4F8F5;
inline constexpr std::uint32_t kPaleInk = 0xF5F7FA;
inline constexpr std::uint32_t kGlassInk = 0xF5F7FC;
inline constexpr std::uint32_t kBarPaleInk = 0xF7FAFC;
inline constexpr std::uint32_t kSoftWhite = 0xF4F5F7;
inline constexpr std::uint32_t kDarkInk = 0x19221E;
inline constexpr std::uint32_t kDeepInk = 0x14201C;
inline constexpr std::uint32_t kBarDarkInk = 0x10151C;
inline constexpr std::uint32_t kSheetInk = 0x20262E;
inline constexpr std::uint32_t kFieldInk = 0x414953;
inline constexpr std::uint32_t kDayInk = 0x15171C;
inline constexpr std::uint32_t kSlate = 0x1B1E26;
inline constexpr std::uint32_t kDayMuted = 0x565C69;
inline constexpr std::uint32_t kDarkMuted = 0xCDD4DE;
inline constexpr std::uint32_t kGlassMuted = 0xD1D9E7;
inline constexpr std::uint32_t kClassicMuted = 0xDBE3DF;
inline constexpr std::uint32_t kClassicArtist = 0xE0E7E4;
inline constexpr std::uint32_t kNoticeMuted = 0x3D4B45;
inline constexpr std::uint32_t kDexHint = 0x4E5A66;
inline constexpr std::uint32_t kSwitcherInk = 0xEDF0EF;
inline constexpr std::uint32_t kStackMuted = 0xCCD1D8;
inline constexpr std::uint32_t kStackGlyph = 0xD8E4FF;
inline constexpr std::uint32_t kOutputMuted = 0xB5B8BA;
inline constexpr std::uint32_t kOutputPanelMuted = 0xABADB3;
inline constexpr std::uint32_t kSettingsDarkMuted = 0xB8C0CF;
inline constexpr std::uint32_t kSliderInk = 0x35413B;
inline constexpr std::uint32_t kSliderLightInk = 0x303A36;
inline constexpr std::uint32_t kMuteInk = 0x1B1E22;

// What a state or an action says.
inline constexpr std::uint32_t kBlue = 0x2F7FE0;
inline constexpr std::uint32_t kAccent = 0x3478FD;
inline constexpr std::uint32_t kSettingsAccent = 0x2563EB;
inline constexpr std::uint32_t kSettingsDarkAccent = 0x3B82F6;
inline constexpr std::uint32_t kFocusBlue = 0x409CFF;
inline constexpr std::uint32_t kKeyFocus = 0x6FB1FF;
inline constexpr std::uint32_t kFieldFocus = 0x8DB7FF;
inline constexpr std::uint32_t kFieldEdge = 0x7F8B9B;
inline constexpr std::uint32_t kMarkBlue = 0x6FA8FF;
inline constexpr std::uint32_t kSwitchOn = 0x387EF7;
inline constexpr std::uint32_t kSwitchOff = 0x687888;
inline constexpr std::uint32_t kCalendarMark = 0x5C96FF;
inline constexpr std::uint32_t kWindowsBlue = 0x0078D4;
inline constexpr std::uint32_t kStartBlue = 0x1975DD;
inline constexpr std::uint32_t kCodeBlue = 0x3D7BFF;
inline constexpr std::uint32_t kChargeBlue = 0x38C3F4;
inline constexpr std::uint32_t kGreen = 0x34C759;
inline constexpr std::uint32_t kDoneGreen = 0x2FC26B;
inline constexpr std::uint32_t kReadyGreen = 0x3BD37F;
inline constexpr std::uint32_t kBatteryGreen = 0x4CD97B;
inline constexpr std::uint32_t kPhoneLinked = 0x9BE4C1;
inline constexpr std::uint32_t kRed = 0xFF3B30;
inline constexpr std::uint32_t kDeepRed = 0xFF453A;
inline constexpr std::uint32_t kBadgeRed = 0xEF4C4C;
inline constexpr std::uint32_t kDangerRed = 0xD93B4B;
inline constexpr std::uint32_t kActiveRed = 0xE04F5F;
inline constexpr std::uint32_t kWarningRed = 0xDA3345;
inline constexpr std::uint32_t kCloseRed = 0xD64545;
inline constexpr std::uint32_t kLowBatteryRed = 0xFF6B5E;
inline constexpr std::uint32_t kBarLowBatteryRed = 0xFF5A5A;
inline constexpr std::uint32_t kHolidayRed = 0xE66B71;
inline constexpr std::uint32_t kSundayRed = 0xFF6B6B;
inline constexpr std::uint32_t kRemoveRed = 0xF66C77;
inline constexpr std::uint32_t kMissingRed = 0xFF8A90;
inline constexpr std::uint32_t kSettingsRed = 0xC52E40;
inline constexpr std::uint32_t kSettingsDarkRed = 0xFF8585;
inline constexpr std::uint32_t kOrange = 0xFF9F0A;
inline constexpr std::uint32_t kWarningBadge = 0xFF9800;
inline constexpr std::uint32_t kNoteOrange = 0xFFB454;
inline constexpr std::uint32_t kTodayOrange = 0xFF6A3D;
inline constexpr std::uint32_t kQuietAccent = 0x9AA4B8;
inline constexpr std::uint32_t kClockViolet = 0x625DE0;
inline constexpr std::uint32_t kRingViolet = 0x7B61FF;
inline constexpr std::uint32_t kBudsBlue = 0x6F8BFF;
inline constexpr std::uint32_t kHighLoadDark = 0xFF6B63;
inline constexpr std::uint32_t kHighLoad = 0xD93025;
inline constexpr std::uint32_t kGaugePoweredDark = 0x74E5B0;
inline constexpr std::uint32_t kGaugePowered = 0x15875A;

// Faces: panels, cards, plates.
inline constexpr std::uint32_t kPanelDark = 0x121720;
inline constexpr std::uint32_t kPanelLight = 0xDEE7ED;
inline constexpr std::uint32_t kPanelLightMiddle = 0xC4D0D9;
inline constexpr std::uint32_t kPanelLightEnd = 0xD5E1E8;
inline constexpr std::uint32_t kRibbonDark = 0x141923;
inline constexpr std::uint32_t kRibbonLight = 0xE0EDF0;
inline constexpr std::uint32_t kHomeDark = 0x171B21;
inline constexpr std::uint32_t kHomeLight = 0xDFE3E8;
inline constexpr std::uint32_t kBarHover = 0x121C26;
inline constexpr std::uint32_t kBarHoverDark = 0x101216;
inline constexpr std::uint32_t kActivityCard = 0x191B20;
inline constexpr std::uint32_t kDeckCard = 0x111318;
inline constexpr std::uint32_t kChipCard = 0x111216;
inline constexpr std::uint32_t kPillCard = 0x0B0C10;
inline constexpr std::uint32_t kIslandPill = 0x08090B;
inline constexpr std::uint32_t kIslandPressed = 0x1A1A1A;
inline constexpr std::uint32_t kCoverPlaceholder = 0x3A3F4A;
inline constexpr std::uint32_t kPillPlaceholder = 0x2C313B;
inline constexpr std::uint32_t kBarPlaceholder = 0x30343C;
inline constexpr std::uint32_t kLevelInk = 0x232A35;
inline constexpr std::uint32_t kInlineNotice = 0x28466A;
inline constexpr std::uint32_t kSheetDark = 0x20252D;
inline constexpr std::uint32_t kSheetLight = 0xF3F7FA;
inline constexpr std::uint32_t kKeyDark = 0x343943;
inline constexpr std::uint32_t kFieldDark = 0x434B56;
inline constexpr std::uint32_t kOutputCard = 0x202324;
inline constexpr std::uint32_t kOutputKey = 0x303236;
inline constexpr std::uint32_t kOutputKeyLit = 0x383B40;
inline constexpr std::uint32_t kOutputTrack = 0x787878;
inline constexpr std::uint32_t kOutputGround = 0x0C0D10;
inline constexpr std::uint32_t kGlassCard = 0x364758;
inline constexpr std::uint32_t kGlassInactive = 0x182634;
inline constexpr std::uint32_t kOverviewShade = 0x0B0E14;
inline constexpr std::uint32_t kPhoneGround = 0x101713;
inline constexpr std::uint32_t kSwitcherFace = 0x59625F;
inline constexpr std::uint32_t kSwitcherShade = 0x474F4F;
inline constexpr std::uint32_t kSwitcherRing = 0xEBF2FF;
inline constexpr std::uint32_t kPreviewFace = 0x383D3A;
inline constexpr std::uint32_t kSnapPanel = 0x5A6868;
inline constexpr std::uint32_t kSnapHint = 0x202730;
inline constexpr std::uint32_t kDexField = 0x14181E;
inline constexpr std::uint32_t kNoticeDark = 0x2A3331;
inline constexpr std::uint32_t kNoticeLight = 0xF7FFF9;
inline constexpr std::uint32_t kEditKey = 0x2D353A;
inline constexpr std::uint32_t kBannerEdge = 0xC4C7CE;
inline constexpr std::uint32_t kBannerFace = 0xF6F7F9;
inline constexpr std::uint32_t kBannerShade = 0xD3D6DC;
inline constexpr std::uint32_t kBudsGround = 0x16181C;
inline constexpr std::uint32_t kBudsLow = 0xFFBC66;
inline constexpr std::uint32_t kPosterGround = 0x181A20;
inline constexpr std::uint32_t kStackGround = 0x182137;
inline constexpr std::uint32_t kTileBlue = 0x64B6FF;
inline constexpr std::uint32_t kTipFace = 0x10141C;
inline constexpr std::uint32_t kTipShade = 0x1A1F29;
inline constexpr std::uint32_t kStackDotOn = 0x526078;
inline constexpr std::uint32_t kStackDot = 0x8793A6;
inline constexpr std::uint32_t kCaptureGround = 0x15181D;
inline constexpr std::uint32_t kClockHover = 0x24262C;

// Glass: lights, shades and rims.
inline constexpr std::uint32_t kGlassTint = 0x0D1014;
inline constexpr std::uint32_t kGlassShade = 0x060E18;
inline constexpr std::uint32_t kGlassDeepShade = 0x050C14;
inline constexpr std::uint32_t kGlassLight = 0xECF4FF;
inline constexpr std::uint32_t kGlassGlow = 0xDDE8F9;
inline constexpr std::uint32_t kGlassEdge = 0x5A7092;
inline constexpr std::uint32_t kTileLight = 0xD6E8FF;
inline constexpr std::uint32_t kKnobLight = 0xEAF5FF;
inline constexpr std::uint32_t kKnobGlow = 0xD7E7FA;
inline constexpr std::uint32_t kKnobEdge = 0x546C8E;
inline constexpr std::uint32_t kTileShade = 0x020913;
inline constexpr std::uint32_t kLensShade = 0x08101B;
inline constexpr std::uint32_t kScrollThumb = 0xD5DFD9;
inline constexpr std::uint32_t kWaveTrack = 0x8E9695;
inline constexpr std::uint32_t kSliderTrack = 0x8B9692;
inline constexpr std::uint32_t kSliderBack = 0x77817F;

// The Fluid interface.
inline constexpr std::uint32_t kFluidInk = 0x262834;
inline constexpr std::uint32_t kFluidWhite = 0xFCFCFD;
inline constexpr std::uint32_t kFluidFace = 0x121316;
inline constexpr std::uint32_t kFluidMuted = 0x6E717A;
inline constexpr std::uint32_t kFluidDarkMuted = 0xB2B7C6;
inline constexpr std::uint32_t kFluidAmber = 0xFFD396;
inline constexpr std::uint32_t kFluidRose = 0xE8BED0;
inline constexpr std::uint32_t kFluidViolet = 0xAE9CE8;
inline constexpr std::uint32_t kFluidLilac = 0xBEAAF0;
inline constexpr std::uint32_t kFluidTeal = 0x244452;
inline constexpr std::uint32_t kFluidNight = 0x242634;
inline constexpr std::uint32_t kFluidPlum = 0x3E2A3A;
inline constexpr std::uint32_t kFluidUmber = 0x643628;
inline constexpr std::uint32_t kFluidCopper = 0xE9AA88;
inline constexpr std::uint32_t kFluidPeach = 0xECBCA8;
inline constexpr std::uint32_t kFluidApricot = 0xECB8A4;
inline constexpr std::uint32_t kFluidShell = 0xEECEC0;
inline constexpr std::uint32_t kFluidGlint = 0xFFE4D6;
inline constexpr std::uint32_t kFluidGlow = 0xFFE0D0;

// Live activities.
inline constexpr std::uint32_t kChargeDeep = 0x1D4EF5;
inline constexpr std::uint32_t kChargeViolet = 0x8160FD;
inline constexpr std::uint32_t kBudsGlow = 0xB9CCF0;
inline constexpr std::uint32_t kBudsTop = 0x233B6E;
inline constexpr std::uint32_t kBudsBottom = 0x0B1020;
inline constexpr std::uint32_t kPhoneGlow = 0x5AA2FF;
inline constexpr std::uint32_t kPhoneDeep = 0x3E6FD8;
inline constexpr std::uint32_t kClockTop = 0x4A365F;
inline constexpr std::uint32_t kClockMiddle = 0x1D2939;
inline constexpr std::uint32_t kClockBottom = 0x210708;
inline constexpr std::uint32_t kSourceBlue = 0x6889B9;
inline constexpr std::uint32_t kSourceLow = 0xEB8B37;
inline constexpr std::uint32_t kSourceSaver = 0x50BD80;
inline constexpr std::uint32_t kSourceAudio = 0x8D75D0;
inline constexpr std::uint32_t kRimBlue = 0x698AFF;

// Bar widgets and their studio.
inline constexpr std::uint32_t kSun = 0xFFC233;
inline constexpr std::uint32_t kMoon = 0xD8DEF0;
inline constexpr std::uint32_t kRain = 0x6FB6FF;
inline constexpr std::uint32_t kStudioSun = 0xEAC575;
inline constexpr std::uint32_t kStudioRain = 0x7BB4F4;
inline constexpr std::uint32_t kStudioDial = 0xEEEEEF;
inline constexpr std::uint32_t kStudioTick = 0xB1B1B4;
inline constexpr std::uint32_t kStudioHour = 0x323235;
inline constexpr std::uint32_t kStudioHand = 0x171719;
inline constexpr std::uint32_t kStudioMinute = 0x56AAC5;
inline constexpr std::uint32_t kStudioHub = 0x55ABC8;
inline constexpr std::uint32_t kPlaceFill = 0x5A9BE6;
inline constexpr std::uint32_t kPlaceEdge = 0x86B5FF;
inline constexpr std::uint32_t kPlaceMark = 0xCBE4FF;
inline constexpr std::uint32_t kPlaceTag = 0x244675;
inline constexpr std::uint32_t kPlaceTagEdge = 0xD1E6FF;
inline constexpr std::uint32_t kStudioAccentLight = 0x1765B5;
inline constexpr std::uint32_t kStudioAccent = 0x80B9FA;
inline constexpr std::uint32_t kStudioMintLight = 0x267857;
inline constexpr std::uint32_t kStudioMint = 0x8AC9A8;

// Desktop widgets.
inline constexpr std::uint32_t kWidgetPale = 0xF5F5F7;
inline constexpr std::uint32_t kWidgetDark = 0x111114;
inline constexpr std::uint32_t kWidgetDarkMuted = 0xA8A8B0;
inline constexpr std::uint32_t kWidgetMuted = 0x6B6B73;
inline constexpr std::uint32_t kWidgetDarkTrack = 0x3A3C42;
inline constexpr std::uint32_t kWidgetTrack = 0xE6E6EA;
inline constexpr std::uint32_t kWidgetDarkCard = 0x26282C;
inline constexpr std::uint32_t kWidgetCard = 0xFBFBFD;
inline constexpr std::uint32_t kWidgetNavyMuted = 0xC9D6F2;
inline constexpr std::uint32_t kWidgetNavyTrack = 0x1F3C78;
inline constexpr std::uint32_t kWidgetNavyFill = 0xA9CCFF;
inline constexpr std::uint32_t kWidgetNavy = 0x16479B;
inline constexpr std::uint32_t kWidgetWarn = 0xFFE09A;
inline constexpr std::uint32_t kWidgetCool = 0xD2EAFF;
inline constexpr std::uint32_t kWidgetOnFill = 0x1B1D26;
inline constexpr std::uint32_t kWidgetRed = 0xFFA8A8;
inline constexpr std::uint32_t kWidgetDeepRed = 0x9A2233;
inline constexpr std::uint32_t kWidgetNight = 0x1B2D66;
inline constexpr std::uint32_t kWidgetDusk = 0x1B458E;
inline constexpr std::uint32_t kWidgetGlow = 0x5CA0FF;
inline constexpr std::uint32_t kWidgetGlowDeep = 0x4A90FF;
inline constexpr std::uint32_t kWidgetLow = 0xE25C5C;
inline constexpr std::uint32_t kWidgetCharged = 0x5FBF6B;
inline constexpr std::uint32_t kWidgetStorage = 0x58B6CF;
inline constexpr std::uint32_t kWidgetMemory = 0x4F8BF0;
inline constexpr std::uint32_t kWidgetDone = 0x34A853;
inline constexpr std::uint32_t kWidgetRainPale = 0x8CC4FF;
inline constexpr std::uint32_t kWidgetRain = 0x2F6FDB;
inline constexpr std::uint32_t kBriefingStart = 0xE9C564;
inline constexpr std::uint32_t kBriefingEnd = 0x28C7CD;
inline constexpr std::uint32_t kClockRingStart = 0x9D70FF;
inline constexpr std::uint32_t kClockRingMiddle = 0x1BDBF1;
inline constexpr std::uint32_t kClockRingEnd = 0x1D26F6;
inline constexpr std::uint32_t kDialInk = 0x171A20;
inline constexpr std::uint32_t kDialMuted = 0x9A9DA3;
inline constexpr std::uint32_t kDialSecond = 0xE5483B;

// The settings window.
inline constexpr std::uint32_t kSettingsDark = 0x0E1015;
inline constexpr std::uint32_t kSettingsDarkStroke = 0x363A46;
inline constexpr std::uint32_t kSettingsDarkInk = 0xF8F9FB;
inline constexpr std::uint32_t kSettingsDarkTint = 0x283246;
inline constexpr std::uint32_t kSettingsDarkFaint = 0x7E8494;
inline constexpr std::uint32_t kSettingsLight = 0xF2F4F8;
inline constexpr std::uint32_t kSettingsStroke = 0xDCDFE6;
inline constexpr std::uint32_t kSettingsInk = 0x13161C;
inline constexpr std::uint32_t kSettingsMuted = 0x4E5565;
inline constexpr std::uint32_t kSettingsTint = 0xE8EFFD;
inline constexpr std::uint32_t kSettingsFaint = 0x9BA2B0;
inline constexpr std::uint32_t kSettingsFluid = 0xF3F1F0;
inline constexpr std::uint32_t kSettingsFluidDark = 0x181B27;
inline constexpr std::uint32_t kSettingsFluidSurface = 0xEBC5B1;
inline constexpr std::uint32_t kSettingsFluidDarkSurface = 0x292532;
inline constexpr std::uint32_t kSettingsFluidStroke = 0x83736E;
inline constexpr std::uint32_t kSettingsFluidDarkStroke = 0xE2D2F8;
inline constexpr std::uint32_t kSettingsFluidTint = 0xF5EDFA;
inline constexpr std::uint32_t kSettingsFluidDarkTint = 0x77718C;

// The small pictures in the settings.
inline constexpr std::uint32_t kArtViolet = 0x7C5CB8;
inline constexpr std::uint32_t kArtSlate = 0x586A9A;
inline constexpr std::uint32_t kArtTeal = 0x008080;
inline constexpr std::uint32_t kArtCornflower = 0x6495ED;
inline constexpr std::uint32_t kArtWallTop = 0x6C8DF2;
inline constexpr std::uint32_t kArtWallBottom = 0xB07CE8;
inline constexpr std::uint32_t kArtAppOrange = 0xEF741D;
inline constexpr std::uint32_t kArtAppGreen = 0x55AF39;
inline constexpr std::uint32_t kArtAppViolet = 0x7868CF;
inline constexpr std::uint32_t kArtAppAmber = 0xDA9B20;
inline constexpr std::uint32_t kArtHome = 0xE9EDF5;
inline constexpr std::uint32_t kArtGlassGround = 0x456A7A;
inline constexpr std::uint32_t kArtClassicGround = 0x454B50;

// The sound output page.
inline constexpr std::uint32_t kOutputTop = 0x08090A;
inline constexpr std::uint32_t kOutputPlay = 0x242628;
inline constexpr std::uint32_t kOutputRow = 0x36393B;
inline constexpr std::uint32_t kOutputSlider = 0x56595B;
inline constexpr std::uint32_t kOutputLine = 0x393C3E;

// Weather on the widgets.
inline constexpr std::uint32_t kRainTop = 0x44648C;
inline constexpr std::uint32_t kRainBottom = 0x5A6C8A;
inline constexpr std::uint32_t kNightTop = 0x27315E;
inline constexpr std::uint32_t kNightBottom = 0x4C4080;
inline constexpr std::uint32_t kCloudTop = 0x61789A;
inline constexpr std::uint32_t kCloudBottom = 0x8798AE;

// The dock's folder picture.
inline constexpr std::uint32_t kFolderBack = 0xD68B24;
inline constexpr std::uint32_t kFolderPaper = 0xFFFDF5;
inline constexpr std::uint32_t kFolderFront = 0xFFC652;
inline constexpr std::uint32_t kFolderShine = 0xFFE8AA;

// The charging lights of the island.
inline constexpr std::uint32_t kLightDeep = 0x1D4EF6;
inline constexpr std::uint32_t kLightSky = 0x1B8CF1;
inline constexpr std::uint32_t kLightCyan = 0x1BA8F1;
inline constexpr std::uint32_t kLightBlue = 0x2A5CF6;
inline constexpr std::uint32_t kLightIce = 0x36C6F4;

// The interface pictures' glass.
inline constexpr std::uint32_t kArtFluidGlass = 0xF4EEF8;
inline constexpr std::uint32_t kArtGlass = 0x9BA6B1;
inline constexpr std::uint32_t kArtClassic = 0x7E878C;
inline constexpr std::uint32_t kFailedActivity = 0xE5534B;
inline constexpr std::uint32_t kFocusActivity = 0x1FA37A;
inline constexpr std::uint32_t kArtField = 0x1B1C22;

// The battery pill.
inline constexpr std::uint32_t kPillInk = 0x0F1512;
inline constexpr std::uint32_t kPillShellDark = 0x55605B;
inline constexpr std::uint32_t kPillShell = 0x2A322E;
inline constexpr std::uint32_t kPillTrackDark = 0xA7B0AB;
inline constexpr std::uint32_t kPillLowDark = 0xE0606C;
inline constexpr std::uint32_t kPillLow = 0xB92835;
inline constexpr std::uint32_t kPillRest = 0x8A9690;

// The glow presets of the Fluid interface.
inline constexpr std::uint32_t kGlowOrange = 0xFF8A3D;
inline constexpr std::uint32_t kGlowPink = 0xFF5C9E;
inline constexpr std::uint32_t kGlowViolet = 0x9A6BFF;
inline constexpr std::uint32_t kGlowBlue = 0x3D9BFF;
inline constexpr std::uint32_t kGlowGreen = 0x3DD68C;
inline constexpr std::uint32_t kGlowPresets[] = {kGlowOrange, kGlowPink, kGlowViolet, kGlowBlue, kGlowGreen};
inline constexpr std::uint32_t kGlowSilver = 0xE4EAF4;

// The marks of assistants and other sources.
inline constexpr std::uint32_t kActivity = 0x5269CA;
inline constexpr std::uint32_t kChatGPT = 0x10A37F;
inline constexpr std::uint32_t kClaude = 0xD97757;
inline constexpr std::uint32_t kGemini = 0x4285F4;

// Colours matched to a reference by eye, between two steps of a byte.
struct Tone {
    float r, g, b;
};
inline constexpr Tone kCornerPanel{.137f, .165f, .192f};
inline constexpr Tone kCapsule{.08f, .09f, .11f};
inline constexpr Tone kCapsuleInk{.035f, .035f, .035f};
inline constexpr Tone kPhotoAccent{.9f, .3f, .34f};
inline constexpr Tone kIslandTrack{.24f, .27f, .33f};
inline constexpr Tone kBannerShadow{.055f, .062f, .078f};
inline D2D1_COLOR_F Of(const Tone& tone, float alpha = 1) { return {tone.r, tone.g, tone.b, alpha}; }

}  // namespace otb::colour
