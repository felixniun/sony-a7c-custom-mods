/* MIT License
 * HevcRec.mod v0.23 -- Hybrid H.265 (8-bit 4:2:0 ONLY) + 1080p60p/50p HEVC
 * + optional UI-Thread On-Screen Status Banner (default Off)
 * + 4K 60M/100M dual-menu adaptive bitrate (Auto Save / 40M / 45M / 60M / 75M / 100M)
 * + 1080p 60p/50p selectable bitrate (50M Stock / 25M / 35M / 75M / 100M)
 * + Cine422.mod zero-conflict coexistence (no Cine422 address writes)
 * + No PlayMovie GOT hook and no MprIfCallback .bss hook (v0.22 playback-freeze fix)
 * for Sony ILCE-7C (a7C) FW 2.00 (/version.txt == 39119_05.2021111501).
 *
 * Architecture:
 *   Pure-RAM SMOD v2 + SMNU submenu (default OFF, zero camera flash/eMMC writes, zero /tmp/ writes,
 *   zero Backup.bin writes, zero RWX pages).
 *   Optional top-edge 2-line Sony native Label banner (60 Hz UI-thread onAnimate ticker,
 *   default Off / zero widget creation) showing active status, while also logging to
 *   /tmp_bt/mods/hevc_rec.log. No assert/abort/exit/signal/power/kill interception hooks.
 *
 * Submenu (MENU -> Mods -> H265 Video v0.23 >):
 *   - Mod Status: OFF (default) | ON
 *   - Mode (cfg[0], live-editable while ON):
 *       0 = Dry-Run (Log)  : 100% pass-through (zero patches), logs EnterRec/PreRecStart/RecStart
 *       1 = Mux-Only HEVC  : EnterRec VCodec 2->9 + 4-site libmpr fileFormat 0x0F->0x05
 *                            (Linux HEVC muxer + stock AVC encoder; ZERO /dev/mem access)
 *       2 = Hybrid HEVC    : EnterRec VCodec 2->9 + 4-site libmpr fileFormat 0x0F->0x05
 *                            + av-cam.bin PA 0x03691606 0x2004->0xE01D (stub dispatch)
 *                            (Must be enabled/switched in Photo P/A/S/M mode!)
 *       3 = Hybrid+PreRec  : Same as Mode 2, plus PreRecStart VCodec 2->9
 *   - Bitrate (cfg[1], 4K, live-editable while ON):
 *       0 = Auto Save (60M menu->45M, 100M menu->60M) | 1 = 40M | 2 = 45M
 *       3 = 60M | 4 = 75M | 5 = 100M
 *   - OSD Banner (cfg[2]): 0 = Off (default, zero UI intrusion) | 1 = On
 *   - Target (cfg[3], live-editable while ON):
 *       0 = 4K+1080p60/50 | 1 = 4K Only | 2 = 1080p60/50 Only
 *   - 1080p Rate (cfg[4], live-editable while ON):
 *       0 = 50M Stock | 1 = 25M | 2 = 35M | 3 = 75M | 4 = 100M
 */

#include <stdint.h>
#include <stddef.h>

#define HR_STATE_MAGIC          0x48565238u /* "HVR8" */

#define HR_MODE_DRYRUN          0u
#define HR_MODE_MUX_ONLY        1u
#define HR_MODE_HYBRID          2u
#define HR_MODE_HYBRID_PREREC   3u

/* Verified ILCE-7C FW 2.00 (39119_05.2021111501) Linux offsets */
#define LIBOBJ_PLT_LO           0x001076b4u
#define LIBOBJ_PLT_HI           0x0010f50cu
#define GOT_OBJ_ASSERT_OFF      0x013cf490u /* __assert_fail in libObj.so */
#define GOT_OBJ_POSTRECSTOP_OFF 0x013cf4d0u /* _ZN5MprIf11PostRecStopEv */
#define GOT_OBJ_PRERECSTART_OFF 0x013cf5bcu /* _ZN5MprIf11PreRecStartEPNS_16PreRecStartParamE */
#define GOT_OBJ_EXITREC_OFF     0x013cff5cu /* _ZN5MprIf7ExitRecEPNS_12ExitRecParamEm */
#define GOT_OBJ_ABORT_OFF       0x013d0188u /* abort@GLIBC_2.4 in libObj.so */
#define GOT_OBJ_ENTERREC_OFF    0x013d0934u /* _ZN5MprIf8EnterRecEPNS_13EnterRecParamEmm */
#define GOT_OBJ_RECSTOP_OFF     0x013d0eb4u /* _ZN5MprIf7RecStopEPNS_14RecTargetParamEmb */
#define GOT_OBJ_RECSTART_OFF    0x013d12a8u /* _ZN5MprIf8RecStartEPNS_14RecTargetParamEm */
#define GOT_OBJ_SETRECQ_OFF     0x013d0b4cu /* _ZN5MprIf13SetRecQualityEPNS_13VQualityParamEm */
#define GOT_OBJ_SETPOWER_OFF    0x013cf498u /* mcmn_drv_setpowermode in libObj.so */
#define GOT_OBJ_PTHKILL_OFF     0x013cf6c4u /* pthread_kill in libObj.so */
#define GOT_OBJ_KILL_OFF        0x013cfb40u /* kill@GLIBC_2.4 in libObj.so */
#define GOT_OBJ_POWEROFF_OFF    0x013d1570u /* _ZN5MprIf8PowerOffEm in libObj.so */
#define OFF_OBJ_GOT_PLAY_MOVIE  0x013d154cu /* _ZN5MprIf9PlayMovieEmN3MPR7EntryIdEPNS0_8RSMPointEPNS_13PlayMovieCtrlE */
#define GOT_OBJ_EXIT_OFF        0x013d158cu /* exit@GLIBC_2.4 in libObj.so */
#define GOT_OBJ_WS_INST_OFF     0x013d656cu /* WidgetSystem::s_instance GOT entry in libObj.so */

#define GOT_MPR_ASSERT_OFF      0x00c48fe4u /* __assert_fail in libmpr.so */

/* libmpr.so RW .data: AVI_CONF_PROF_DEF_SET_MP4_XAVC_HEVC_LPCM (stock has zero 60M entries) */
#define OFF_MPR_HEVC_LPCM_PROF  0x00c516c0u
#define HEVC_LPCM_ENTRY_CNT     6u
#define HEVC_LPCM_ENTRY_STRIDE  0x98u
#define HEVC_LPCM_OFF_CODEC     0x08u
#define HEVC_LPCM_OFF_RECQ      0x10u
#define HEVC_LPCM_OFF_4CC       0x40u
#define HEVC_LPCM_OFF_AVG       0x4cu
#define HEVC_LPCM_OFF_MAX       0x50u
#define HEVC_LPCM_OFF_SIZE      0x5cu
#define HEVC_LPCM_STOCK_CODEC   0x00000006u
#define HEVC_LPCM_STOCK_RECQ    0x0000000cu
#define HEVC_LPCM_STOCK_4CC     0x68766331u
#define HEVC_LPCM_STOCK_AVG     0x00017ae8u
#define HEVC_LPCM_STOCK_MAX     0x000186a0u
#define HEVC_LPCM_STOCK_SIZE    0x0f000870u

#define HR_TARGET_BOTH          0u  /* 4K + 1080p60/50 */
#define HR_TARGET_4K_ONLY       1u  /* 4K only */
#define HR_TARGET_HD_ONLY       2u  /* 1080p60/50 only */

#define HR_HD_RATE_50M_STOCK    0u
#define HR_HD_RATE_25M          1u
#define HR_HD_RATE_35M          2u
#define HR_HD_RATE_75M          3u
#define HR_HD_RATE_100M         4u

/* v0.19 4K 60M/100M & v0.23 1080p 50M adaptive bitrate profiles (kbps + RTOS HRD words +0x38..+0x48) */
#define HEVC_LPCM_RECQ_60M      0x0au
#define HEVC_LPCM_RECQ_100M     0x0cu
#define HEVC_LPCM_RECQ_HD_50M   0x0eu

struct hr_rate_profile {
    uint32_t avg_kbps;
    uint32_t max_kbps;
    uint32_t w38;
    uint32_t w3c;
    uint32_t w40;
    uint32_t w44;
    uint32_t w48;
};

/* 4K index: 0=40M, 1=45M, 2=60M, 3=75M, 4=100M (all Sony High Tier Level 5.2 0x0001009c) */
static const struct hr_rate_profile HR_PROFILES[5] = {
    { 37000u,  40000u, 0x0008d24cu, 6u, 0x00002624u, 4u, 0x00026259u },
    { 42000u,  45000u, 0x000a0379u, 6u, 0x00002ae9u, 4u, 0x0002aea4u },
    { 57000u,  60000u, 0x000d9700u, 6u, 0x00003937u, 4u, 0x00039386u },
    { 72000u,  75000u, 0x00112a87u, 7u, 0x000023c2u, 5u, 0x00025316u },
    { 97000u, 100000u, 0x00172068u, 7u, 0x00002faeu, 5u, 0x00031974u },
};

/* 1080p60p/50p index: 0=50M Stock, 1=25M, 2=35M, 3=75M, 4=100M */
static const struct hr_rate_profile HR_HD_PROFILES[5] = {
    { 48000u,  50000u, 0x000bebc1u, 6u, 0x00003937u, 4u, 0x00039386u },
    { 24000u,  26000u, 0x0005f5e0u, 6u, 0x00001c9bu, 4u, 0x0001c9c3u },
    { 33000u,  35000u, 0x0008583au, 6u, 0x0000280du, 4u, 0x000280e3u },
    { 72000u,  75000u, 0x00112a87u, 7u, 0x000023c2u, 5u, 0x00025316u },
    { 97000u, 100000u, 0x00172068u, 7u, 0x00002faeu, 5u, 0x00031974u },
};

/* 1080p 60p/50p LPCM hvc1 profile entries in libmpr.so tbl[16] (base 0x00C4C4D0) */
#define OFF_MPR_LPCM_HD0        0x00c4d440u
#define OFF_MPR_LPCM_HD1        0x00c4d4d8u
#define OFF_MPR_LPCM_HD2        0x00c4d6a0u
#define OFF_MPR_LPCM_HD3        0x00c4d738u
#define LPCMHD_ENTRY_CNT        4u
#define LPCMHD_OFF_CODEC        0x08u
#define LPCMHD_OFF_R1           0x0cu
#define LPCMHD_OFF_RECQ         0x10u
#define LPCMHD_OFF_AUTYPE       0x14u
#define LPCMHD_OFF_R2           0x18u
#define LPCMHD_OFF_4CC          0x40u
#define LPCMHD_OFF_SIZE         0x5cu
#define LPCMHD_OFF_APRF         0x64u
#define LPCMHD_APRF_LEN         0x34u
#define LPCMHD_OFF_MP4A         0x74u
#define LPCMHD_STOCK_R1         0x0000000cu
#define LPCMHD_STOCK_RECQ_AVC   0x00000008u
#define LPCMHD_STOCK_AUTYPE     0x00000002u
#define LPCMHD_STOCK_R2         0x00000002u
#define LPCMHD_STOCK_SIZE       0x07800438u
#define LPCMHD_STOCK_MP4A       0x6d703461u /* "mp4a" */
#define LPCMHD_PATCH_RECQ       0x0000000eu /* 50M XAVC S HD */
#define LPCMHD_PATCH_AUTYPE     0x00000001u /* LPCM */

static const uint8_t HR_LPCM_APRF[LPCMHD_APRF_LEN] = {
    0x2Cu,0x00u,0x00u,0x00u,0x46u,0x52u,0x50u,0x41u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,
    0x4Du,0x43u,0x50u,0x4Cu,0x0Fu,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x06u,0x00u,0x00u,
    0x00u,0x06u,0x00u,0x00u,0x80u,0xBBu,0x00u,0x00u,0x02u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,
    0x00u,0x00u,0x00u,0x00u
};

/* Verified 38-byte RTOS stream dispatch stubs (PA 0x03691642) */
#define PA_STREAM_STUB          0x03691642u
#define STREAM_STUB_LEN         38u
#define INSN_ST_HEVC_BR         0xE01Du /* b.n 0x03691644 */

static const uint8_t HR_STUB_STOCK[STREAM_STUB_LEN] = {
    0x8Bu,0xF3u,0x69u,0xFBu,0x23u,0x68u,0x05u,0x46u,0x18u,0x68u,0xE3u,0xF1u,0x7Bu,0xF0u,0x01u,0x23u,
    0x00u,0x93u,0x21u,0x4Bu,0x7Bu,0x44u,0x02u,0x93u,0x40u,0xF2u,0x5Du,0x13u,0x03u,0x93u,0x1Fu,0x4Bu,
    0x7Bu,0x44u,0x40u,0xB2u,0x01u,0x90u
};
/* PATCH0: 4K + 1080p60/50 -> 0x0E; everything else -> 0x04 */
static const uint8_t HR_STUB_PATCH0[STREAM_STUB_LEN] = {
    0x43u,0xE0u,0x0Eu,0x20u,0x2Bu,0x8Fu,0xDBu,0x09u,0x1Eu,0x2Bu,0x0Bu,0xD2u,0x0Fu,0x2Bu,0x08u,0xD1u,
    0x95u,0xF8u,0x48u,0x30u,0x04u,0x3Bu,0x01u,0x2Bu,0x03u,0xD8u,0x95u,0xF8u,0x49u,0x30u,0x00u,0x2Bu,
    0x00u,0xD1u,0x04u,0x20u,0x32u,0xE0u
};
/* PATCH1: 1080p60/50 only -> 0x0E; everything else -> 0x04 */
static const uint8_t HR_STUB_PATCH1[STREAM_STUB_LEN] = {
    0x43u,0xE0u,0x0Eu,0x20u,0x2Bu,0x8Fu,0xDBu,0x09u,0x00u,0xBFu,0x00u,0xBFu,0x0Fu,0x2Bu,0x08u,0xD1u,
    0x95u,0xF8u,0x48u,0x30u,0x04u,0x3Bu,0x01u,0x2Bu,0x03u,0xD8u,0x95u,0xF8u,0x49u,0x30u,0x00u,0x2Bu,
    0x00u,0xD1u,0x04u,0x20u,0x32u,0xE0u
};
/* PATCH2: 4K only -> 0x0E; everything else -> 0x04 */
static const uint8_t HR_STUB_PATCH2[STREAM_STUB_LEN] = {
    0x43u,0xE0u,0x0Eu,0x20u,0x2Bu,0x8Fu,0xDBu,0x09u,0x1Eu,0x2Bu,0x0Bu,0xD2u,0x09u,0xE0u,0x00u,0xBFu,
    0x00u,0xBFu,0x00u,0xBFu,0x00u,0xBFu,0x00u,0xBFu,0x00u,0xBFu,0x00u,0xBFu,0x00u,0xBFu,0x00u,0xBFu,
    0x00u,0xBFu,0x04u,0x20u,0x32u,0xE0u
};

/* av-cam.bin RTOS config_start_param_hevc[0..3] (0x03EA50D8, 4 x 0x60 = 0x180B)
 * create_ch[93..94] (0x03EAAAC4, 2 x 0x28 = 0x50B) and
 * create_ch[95..96] (0x03EAAB14, 2 x 0x28 = 0x50B) */
#define PA_HEVC_CFG             0x03EA50D8u
#define HEVC_CFG_ENTRY_CNT      4u
#define HEVC_CFG_ENTRY_SIZE     0x60u
#define HEVC_CFG_TOTAL_SIZE     0x180u
#define PA_HEVC_CH93            0x03EAAAC4u
#define PA_HEVC_CH95            0x03EAAB14u
#define HEVC_CH_ENTRY_CNT       2u
#define HEVC_CH_ENTRY_SIZE      0x28u
#define HEVC_CH_TOTAL_SIZE      0x50u
#define HEVC_CH93_PAIR_SIZE     0x50u
#define HEVC_CFG_OFF_PQ         0x14u
#define HEVC_CFG_OFF_ID         0x18u
#define HEVC_CFG_OFF_PROFILE    0x23u
#define HEVC_CFG_OFF_LEVEL      0x24u
#define HEVC_CFG_OFF_TIER       0x25u
#define HEVC_CFG_OFF_CHROMA     0x26u
#define HEVC_CFG_OFF_BITDEPTH   0x27u
#define HEVC_CFG_OFF_EBC_LD     0x28u
#define HEVC_CFG_OFF_EBC_CD     0x29u
#define HEVC_CFG_OFF_HRD38      0x38u
#define HEVC_CH_OFF_PQ          0x10u
#define HEVC_CH_OFF_ID          0x14u
#define HEVC_CH_OFF_CHROMA      0x1cu
#define HEVC_CH_OFF_BITDEPTH    0x1du
#define HEVC_CH_OFF_CODEC_BYTE  0x1eu
#define HEVC_CH_OFF_EBC_LD      0x20u
#define HEVC_CH_OFF_EBC_CD      0x21u
#define HEVC_PQ_60M             0x0cu
#define HEVC_PQ_100M            0x0bu
#define HEVC_PQ_HD              0x0du

/* Verified RTOS stock profile/chroma/bitdepth/ebc field bytes (8-bit 4:2:0 Main only) */
#define HEVC_CFG_STOCK_PROFILE  0x01u
#define HEVC_CFG_STOCK_CHROMA   0x01u
#define HEVC_CFG_STOCK_BITDEPTH 0x00u
#define HEVC_CFG_STOCK_EBC_LD   0x05u
#define HEVC_CFG_STOCK_EBC_CD   0x07u
#define HEVC_CH_STOCK_CHROMA    0x00u
#define HEVC_CH_STOCK_BITDEPTH  0x01u
#define HEVC_CH_STOCK_CODEC     0x02u
#define HEVC_CH_STOCK_21        0x03u
#define HEVC_CH_STOCK_EBC_LD    0x05u
#define HEVC_CH_STOCK_EBC_CD    0x07u


#define LIBMPR_EXITREC_OFF      0x008c120cu /* MprIf::ExitRec (2-arg, Thumb) */
#define LIBMPR_PRERECSTART_OFF  0x008c128cu /* MprIf::PreRecStart (Thumb) */
#define LIBMPR_POSTRECSTOP_OFF  0x008c12e8u /* MprIf::PostRecStop (Thumb) */
#define LIBMPR_RECSTOP_OFF      0x008c7d98u /* MprIf::RecStop (3-arg, Thumb) */
#define LIBMPR_RECSTART_OFF     0x008c7e20u /* MprIf::RecStart (Thumb) */
#define LIBMPR_ENTERREC_OFF     0x008c7e60u /* MprIf::EnterRec (Thumb) */
#define LIBMPR_SETRECQ_OFF      0x008caaf0u /* MprIf::SetRecQuality (Thumb) */

/* Verified ILCE-7C FW 2.00 libObj.so UI symbols (offsets from runtime obj_base, Thumb | 1) */
#define OFF_OBJ_LABEL_SET_TEXT   0x003e8637u /* GEN_Label::setTextDirect(const char*) */
#define OFF_OBJ_LABEL_SET_HALIGN 0x003e86a5u /* GEN_Label::setHorizontalAlign(uint) */
#define OFF_OBJ_LABEL_SET_FONT   0x003e8717u /* GEN_Label::setFont(uint) */
#define OFF_OBJ_LABEL_SET_VALIGN 0x003e87f3u /* GEN_Label::setVerticalAlign(enum) */
#define OFF_OBJ_LABEL_CTOR       0x003e8aa9u /* GEN_Label::GEN_Label() */
#define OFF_OBJ_LABEL_SET_SIZE   0x003e90e9u /* GEN_Label::setSize(float,float) */
#define OFF_OBJ_LABEL_DTOR       0x003e94d9u /* GEN_Label::~GEN_Label() */
#define OFF_OBJ_PANEL_SET_ECOLOR 0x00435efbu /* GEN_Panel::setEdgeColorDirect(CColor const&) */
#define OFF_OBJ_PANEL_SET_COLOR  0x00435f31u /* GEN_Panel::setColorDirect(CColor const&) */
#define OFF_OBJ_PANEL_DTOR       0x00435f69u /* GEN_Panel::~GEN_Panel() */
#define OFF_OBJ_PANEL_CTOR       0x00435ff9u /* GEN_Panel::GEN_Panel() */
#define OFF_OBJ_PANEL_SET_ESIZE  0x0043641fu /* GEN_Panel::setEdgeSize(float,float) */
#define OFF_OBJ_PANEL_SET_SIZE   0x0043643bu /* GEN_Panel::setSize(float,float) */
#define OFF_OBJ_WIDGET_SET_POS   0x0061919du /* Widget::setLocalPos(Vector2 const&) */
#define OFF_OBJ_WIDGET_SET_COLOR 0x006191d5u /* Widget::setFilterColor(CColor const&) */
#define OFF_OBJ_WIDGET_SET_SCALE 0x006191f1u /* Widget::setLocalScale(Vector2 const&) */
#define OFF_OBJ_WIDGET_SET_LAYER 0x0061924du /* Widget::setLayerID(ID const&) */
#define OFF_OBJ_WIDGET_DTOR      0x006192a9u /* Widget::~Widget() */
#define OFF_OBJ_WIDGET_CTOR      0x006192edu /* Widget::Widget() */
#define OFF_OBJ_LAYER_SET_ACTIVE 0x0061ae6fu /* Layer::setActive(bool) */
#define OFF_OBJ_LAYER_SET_CLEAR  0x0061ae99u /* Layer::setClear(bool) */
#define OFF_OBJ_WS_GET_INSTANCE  0x0061ca71u /* WidgetSystem::sys_getInstance() */
#define OFF_OBJ_WS_CREATE_LAYER  0x0061cc89u /* WidgetSystem::createLayer(ID const&) */
#define OFF_OBJ_WS_GET_LAYER     0x0061e791u /* WidgetSystem::getLayer(ID const&) */
#define OFF_OBJ_WS_DESTROY_LAYER 0x0061e7afu /* WidgetSystem::deleteLayer(ID const&) */
#define OFF_OBJ_WGT_ON_ANIMATE   0x00632333u /* WidgetBase::onAnimate() */
#define OFF_OBJ_WGT_SET_ANIMATE  0x00632691u /* WidgetBase::setAnimate(bool) */
#define OFF_OBJ_ID_GEN           0x0066d49du /* ux::core::ID::genID(const char*) */

#define OSD_PANEL_BYTES          0x200u
#define OSD_LABEL_BYTES          0x400u
#define OSD_HALIGN_LEFT          0x02066025u
#define OSD_FONT_ENGLISH         0x02066005u
#define OSD_FONT_CJK             0x02076000u

/* IEEE-754 single-precision float bit patterns (zero VFP / zero soft-float helpers) */
#define F32_1                    0x3f800000u /* 1.0f */
#define F32_4                    0x40800000u /* 4.0f */
#define F32_6                    0x40c00000u /* 6.0f */
#define F32_10                   0x41200000u /* 10.0f */
#define F32_36                   0x42100000u /* 36.0f */
#define F32_48                   0x42400000u /* 48.0f (30px / 0.625) */
#define F32_64                   0x42800000u /* 64.0f */
#define F32_632                  0x441e0000u /* 632.0f */
#define F32_992                  0x44780000u /* 992.0f (620px / 0.625) */
#define F32_0P625                0x3f200000u /* 0.625f */

/* MovieEncoderIf table 0x00a784d0 (pure .rodata; .text ends at 0x0098f38c). */
#define LIBMPR_FMT_ENTRY_OFF    0x00a78530u
#define LIBMPR_FMT_VAL_OFF      0x00a78538u
#define LIBMPR_FMT_ANCHOR_RCT   0x0000001Cu
#define LIBMPR_FMT_ANCHOR_CT    0x00000020u
#define LIBMPR_FMT_HEVC_STOCK   0x0000000Fu
#define LIBMPR_FMT_AVC_SAFE     0x00000005u

/* RecMovieThm (page 0x00589000): XAVC_HEVC (0x90) CodecDrv callback register/unregister sites */
#define LIBMPR_CB_UNREG_ANCH    0x00589260u /* d104 (bne+8), 2020 (movs r0,#0x20) */
#define LIBMPR_CB_UNREG_OFF     0x00589264u /* 210f (movs r1,#0x0f) <-> 2105 (movs r1,#0x05) */
#define LIBMPR_CB_REG_ANCH      0x00589370u /* 4620 (mov r0,r4), 2120 (movs r1,#0x20) */
#define LIBMPR_CB_REG_OFF       0x00589374u /* 220f (movs r2,#0x0f) <-> 2205 (movs r2,#0x05) */
#define INSN_UNREG_ANCH0        0xD104u
#define INSN_UNREG_ANCH1        0x2020u
#define INSN_UNREG_STOCK        0x210Fu
#define INSN_UNREG_SAFE         0x2105u
#define INSN_REG_ANCH0          0x4620u
#define INSN_REG_ANCH1          0x2120u
#define INSN_REG_STOCK          0x220Fu
#define INSN_REG_SAFE           0x2205u

/* MprLibCore::GetCodecInfoForCodecDrv (page 0x008a3000): ContentType=0x100 VCodec=9 FileFormat 0x0f <-> 0x05 */
#define LIBMPR_GCI_ANCH         0x008a3c90u /* 2020 (movs r0,#0x20), 2909 (cmp r1,#9), 6010, d105 */
#define LIBMPR_GCI_OFF          0x008a3c98u /* 220f (movs r2,#0x0f) <-> 2205 (movs r2,#0x05) */
#define INSN_GCI_ANCH0          0x2020u
#define INSN_GCI_ANCH1          0x2909u
#define INSN_GCI_ANCH2          0x6010u
#define INSN_GCI_ANCH3          0xD105u
#define INSN_GCI_STOCK          0x220Fu
#define INSN_GCI_SAFE           0x2205u

/* mp4FileLib_Rec::SetVideoTrackInfo (page 0x00800000): 4K (0xF00) HEVC (0x0F) tbh jump table.
 * Stock table rejects recMode 0x32 (90M) & 0x33 (60M) with 0x00c8 -> 0x800734 (0xB0810001),
 * which made CreateNewMovieResource fail inside OpenRecFile, skipping NewNrtMetadata and
 * crashing CloseRecFile::SetBasicNrtMetadata with NULL deref at m+0x00944b6a.
 * Patch 0x32 -> 0x0040 (100M/97M) and 0x33 -> 0x0036 (60M max / 50M avg).
 */
#define LIBMPR_MP4_TBH_ANCH     0x008005a0u /* e8df f013 (tbh [pc,r3,lsl#1]), 0046 (0x30), 0040 (0x31) */
#define LIBMPR_MP4_TBH_32_OFF   0x008005a8u /* recMode 0x32 (90M): 0x00c8 <-> 0x0040 */
#define LIBMPR_MP4_TBH_33_OFF   0x008005aau /* recMode 0x33 (60M): 0x00c8 <-> 0x0036 */
#define INSN_TBH_ANCH0          0xE8DFu
#define INSN_TBH_ANCH1          0xF013u
#define INSN_TBH_ANCH2          0x0046u
#define INSN_TBH_ANCH3          0x0040u
#define INSN_TBH_ANCH6          0x0036u
#define INSN_TBH_ERR_STOCK      0x00C8u
#define INSN_TBH_32_PATCH       0x0040u
#define INSN_TBH_33_PATCH       0x0036u

/* v0.18: removed PlayerCallback 0x0053e34e NOP and p0 rewrite (caused SIG=0b in
 * RTOS 0x0403xxxx before callback), keeping only clean PERR raw p0 capture. */

/* CodecDrv callback pointer globals in libmpr.so .bss */
#define LIBMPR_BSS_CB0F_OFF     0x00ce2ee8u
#define LIBMPR_BSS_CB05_OFF     0x00ce2ef4u
/* FeaIf::MprIfCallbackPoint (0x566120) reads {fn_ptr, obj_ptr, user_ptr} via 0x52ca10 from this .bss slot */
#define LIBMPR_BSS_MPRCB_OFF    0x00ce976cu

/* Verified ILCE-7C FW 2.00 RTOS (av-cam.bin) physical addresses (exact HevcProbe.mod v1.0) */
#define AVCAM_PA                0x035C6000u
#define ORIL_W0                 0xEA00000Au
#define ORIL_W1                 0x4C49524Fu /* "ORIL" */
#define ORIL_VER                4u
#define ORIL_DATA_VA            0x64587400u
#define ORIL_DATA_SZ            0x000CA5C0u

#define PA_MODE                 0x0428DD24u
#define PA_MWRAP_W              0xFC0A7068u
#define MWRAP_W_PHOTO           0x820u

#define PA_OG_LP726             0x03E917C0u
#define OG_LP726_STOCK          836u

#define PA_HEVC_TBL0            0x03EA50D8u
#define SZ_4K_U32               0x08700F00u

#define PA_STREAM_MOV           0x03691606u
#define PA_STREAM_BR            0x03691608u
#define INSN_ST_AVC             0x2004u
#define INSN_ST_HEVC            0x200Eu
#define INSN_BR_ANCHOR          0xE061u

/* Verified MPR parameter layouts & enums */
#define MPR_CONTENT_XAVCS       0x00000100u
#define MPR_VCODEC_AVC          2u
#define MPR_VCODEC_HEVC         9u

#define PREREC_OFF_CONTENT      0x00u
#define PREREC_OFF_VCODEC       0x14u

#define ENTERREC_STRIDE         0xF0u
#define ENTERREC_MAX_COUNT      4u
#define ENTERREC_OFF_LINE       0x00u
#define ENTERREC_OFF_CONTENT    0x04u
#define ENTERREC_OFF_VQUALITY   0x14u
#define ENTERREC_OFF_FRAMERATE  0x34u
#define ENTERREC_OFF_SCANMODE   0x38u
#define ENTERREC_OFF_VCODEC     0x60u

/* Verified FeaCore per-line config offsets (SetRecQuality/Definition/TvScanMode) */
#define FEAIF_OFF_FEACORE       0x04u
#define FEACORE_LINE_STRIDE     0x108u
#define FEACORE_OFF_VQUALITY    0x16D0u
#define FEACORE_OFF_VRESOLUTION 0x16DCu
#define FEACORE_OFF_FRAMERATE   0x1730u
#define FEACORE_OFF_SCANMODE    0x1734u
#define MPR_VRES_1080P          2u
#define MPR_VRES_4K_UHD         3u
#define MPR_VRES_4K_DCI         4u
#define MPR_VRES_MAX            0x0Eu
#define MPR_VQUAL_MAX           0x29u
#define MPR_FR_MAX              9u
#define MPR_SCAN_MAX            3u
#define MPR_FR_50P              4u
#define MPR_FR_59_94P           5u

#define PAGE_SIZE_4K            0x1000u
#define PAGE_MASK_4K            0xFFFFF000u
#define PROT_R                  1u
#define PROT_RW                 3u
#define PROT_RX                 5u
#define MAP_SHARED              1u

#define HR_QUIESCE_MAX_MS       200u
#define HR_LOG_MAX_BYTES        8192u

/* Linux ARM signals */
#define HR_SIGILL               4
#define HR_SIGTRAP              5
#define HR_SIGABRT              6
#define HR_SIGBUS               7
#define HR_SIGFPE               8
#define HR_SIGSEGV              11
#define HR_NUM_SIGS             6u
#define HR_SA_SIGINFO           0x00000004u
#define HR_SA_RESETHAND         0x80000000u

typedef int32_t (*fn_pre_rec_t)(void *self, void *param);
typedef int32_t (*fn_enter_rec_t)(void *self, void *param, uint32_t count, uint32_t flags);
typedef int32_t (*fn_rec_start_t)(void *self, void *param, uint32_t count);
typedef int32_t (*fn_rec_stop_t)(void *self, void *param, uint32_t count, uint32_t flag);
typedef int32_t (*fn_exit_rec_t)(void *self, void *param, uint32_t count);
typedef int32_t (*fn_post_stop_t)(void *self);
typedef int32_t (*fn_set_recq_t)(void *self, void *param, uint32_t count);
typedef void    (*fn_assert_fail_t)(const char *expr, const char *file, unsigned int line, const char *func);
typedef void    (*fn_abort_t)(void);
typedef void    (*fn_exit_t)(int status);
typedef int32_t (*fn_setpower_t)(uint32_t a, uint32_t b, uint32_t c, uint32_t d);
typedef int32_t (*fn_pthkill_t)(uint32_t tid, int32_t sig);
typedef int32_t (*fn_kill_t)(int32_t pid, int32_t sig);
typedef int32_t (*fn_poweroff_t)(void *self, uint32_t arg);

/* Sony libObj.so UI function pointer types (soft-float ABI: float args passed as uint32_t bits) */
typedef void     (*ui_ctor_fn)(void *);
typedef void     (*ui_unary_fn)(void *);
typedef void     (*ui_bool_fn)(void *, int);
typedef void     (*ui_layer_id_fn)(void *, const uint32_t *);
typedef void     (*ui_vec2_fn)(void *, const uint32_t *);
typedef void     (*ui_size_fn)(void *, uint32_t, uint32_t);
typedef void     (*ui_text_fn)(void *, const char *);
typedef void     (*ui_u32_fn)(void *, uint32_t);
typedef void     (*ui_color_fn)(void *, const uint8_t *);
typedef uint32_t (*ui_id_fn)(const char *);
typedef void    *(*ui_ws_inst_fn)(void);
typedef void    *(*ui_layer_fn)(void *, const uint32_t *);

struct hr_timespec {
    int32_t tv_sec;
    int32_t tv_nsec;
};

struct hr_ksigaction {
    uintptr_t sa_handler;
    uint32_t  sa_flags;
    uintptr_t sa_restorer;
    uint32_t  sa_mask[2];
};

struct hr_state {
    uint8_t  cfg_mode;           /* +0x00: SMNU item 0 (0..3) */
    uint8_t  cfg_bitrate;        /* +0x01: SMNU item 1 (0..5, 4K bitrate) */
    uint8_t  cfg_osd;            /* +0x02: SMNU item 2 (0=Off default, 1=On) */
    uint8_t  cfg_target;         /* +0x03: SMNU item 3 (0=4K+1080p60/50, 1=4K Only, 2=1080p60/50 Only) */
    uint8_t  cfg_hd_rate;        /* +0x04: SMNU item 4 (0=50M Stock, 1=25M, 2=35M, 3=75M, 4=100M) */
    uint8_t  osd_visible;        /* +0x05: 1 if normal/crash banner should be shown */
    uint8_t  rodata_patched;     /* +0x06: 1 if all 4 libmpr sites == 0x05 */
    uint8_t  rtos_patched;       /* +0x07: 1 if av-cam PA 0x03691606 == 0xE01D (stub dispatch) */
    uint8_t  cb_text_patched;    /* +0x08: 1 if libmpr 0x589264/0x589374 == 0x05 */
    uint8_t  av_prof_patched;    /* +0x09: 1 if HEVC_LPCM 4K+HD tables have been updated */
    uint32_t magic;              /* +0x08: "HVR8" */
    uint32_t enabled;            /* +0x08 */
    uint32_t in_hook;            /* +0x0c */
    uint32_t hook_mask;          /* +0x10: b0=Pre, b1=Ent, b2=RS, b8=RSTOP, b9=EXITREC, b10=POSTSTOP, b17=SetRecQuality; no MprCB/PlayMovie bits */
    uint32_t pre_hits;           /* +0x14 */
    uint32_t ent_hits;           /* +0x18 */
    uint32_t rs_hits;            /* +0x1c */
    int32_t  last_rc;            /* +0x20 */
    int32_t  rodata_rc;          /* +0x24 */
    int32_t  rtos_rc;            /* +0x28 */

    /* OSD state (shared with 60 Hz UI-thread ticker) */
    uint32_t osd_attached;       /* +0x2c */
    uint32_t osd_tid;            /* +0x30 */
    uint32_t osd_seq;            /* +0x34: bumped by any thread after updating osd_line1/2 */
    uint32_t osd_drawn_seq;      /* +0x38: last rendered seq on UI thread */
    uint32_t osd_is_crash;       /* +0x3c: 1 = crash latched (red banner, never overwritten) */
    uint32_t osd_ticks;          /* +0x40 */
    int32_t  osd_init_rc;        /* +0x44 */

    uintptr_t obj_base;
    uintptr_t obj_rx_hi;
    uintptr_t obj_rw_lo;
    uintptr_t obj_rw_hi;
    uintptr_t mpr_base;
    uintptr_t mpr_rx_hi;
    uintptr_t mpr_rw_lo;
    uintptr_t mpr_rw_hi;

    fn_pre_rec_t     *slot_pre;
    fn_enter_rec_t   *slot_ent;
    fn_rec_start_t   *slot_rs;
    fn_rec_stop_t    *slot_rstop;
    fn_exit_rec_t    *slot_exitrec;
    fn_post_stop_t   *slot_poststop;
    fn_set_recq_t    *slot_obj_setrecq;
    fn_assert_fail_t *slot_mpr_assert;
    fn_assert_fail_t *slot_obj_assert;
    fn_abort_t       *slot_obj_abort;
    fn_exit_t        *slot_obj_exit;
    fn_setpower_t    *slot_obj_setpower;
    fn_pthkill_t     *slot_obj_pthkill;
    fn_kill_t        *slot_obj_kill;
    fn_poweroff_t    *slot_obj_poweroff;

    fn_pre_rec_t      prev_pre;
    fn_enter_rec_t    prev_ent;
    fn_rec_start_t    prev_rs;
    fn_rec_stop_t     prev_rstop;
    fn_exit_rec_t     prev_exitrec;
    fn_post_stop_t    prev_poststop;
    fn_set_recq_t     prev_obj_setrecq;
    fn_assert_fail_t  prev_mpr_assert;
    fn_assert_fail_t  prev_obj_assert;
    fn_abort_t        prev_obj_abort;
    fn_exit_t         prev_obj_exit;
    fn_setpower_t     prev_obj_setpower;
    fn_pthkill_t      prev_obj_pthkill;
    fn_kill_t         prev_obj_kill;
    fn_poweroff_t     prev_obj_poweroff;

    struct hr_ksigaction old_sa[HR_NUM_SIGS]; /* ILL, TRAP, ABRT, BUS, FPE, SEGV */

    void     *osd_sys;
    void     *osd_layer;
    void     *osd_tlayer;
    uint32_t  osd_layer_id;
    uint32_t  osd_tlayer_id;
    uintptr_t osd_orig_vptr;
    uintptr_t osd_vtable[42];

    uint8_t   osd_panel[OSD_PANEL_BYTES];
    uint8_t   osd_ticker[OSD_PANEL_BYTES];
    uint8_t   osd_label1[OSD_LABEL_BYTES];
    uint8_t   osd_label2[OSD_LABEL_BYTES];

    char      osd_line1[96];
    char      osd_line2[96];
    char      osd_drawn1[96];
    char      osd_drawn2[96];

    char      chunk[512];
    char      line[256];

    /* v0.19/v0.23 RTOS av-cam table backup & bitrate/1080p state */
    uint8_t   rtos_cfg_bak[HEVC_CFG_TOTAL_SIZE];
    uint8_t   rtos_ch93_bak[HEVC_CH_TOTAL_SIZE];
    uint8_t   rtos_ch_bak[HEVC_CH_TOTAL_SIZE];
    uint8_t   lpcmhd_bak[LPCMHD_ENTRY_CNT * HEVC_LPCM_ENTRY_STRIDE];
    uint32_t  rtos_tables_saved;
    uint32_t  lpcm_prof_valid;
    uint32_t  lpcmhd_bak_valid;
    int32_t   last_recq;
    uint32_t  rtos_dirty;        /* v0.20: deferred RTOS HRD/target update requested by cfg/SetRecQuality */
    uint32_t  setrecq_busy;      /* v0.20: recursion guard for SetRecQuality hook */
    uint32_t  cur_recq;          /* v0.21: last valid recq (1..0x29) seen in SetRecQuality */
};

_Static_assert(offsetof(struct hr_state, cfg_mode) == 0u, "cfg_mode must be at bss+0");
_Static_assert(offsetof(struct hr_state, cfg_bitrate) == 1u, "cfg_bitrate must be at bss+1");
_Static_assert(offsetof(struct hr_state, cfg_osd) == 2u, "cfg_osd must be at bss+2");
_Static_assert(offsetof(struct hr_state, cfg_target) == 3u, "cfg_target must be at bss+3");
_Static_assert(offsetof(struct hr_state, cfg_hd_rate) == 4u, "cfg_hd_rate must be at bss+4");
_Static_assert(offsetof(struct hr_state, osd_visible) == 5u, "osd_visible must be at bss+5");
_Static_assert(sizeof(struct hr_state) <= 8192u, "hr_state must fit in --bss 8192");

#ifndef HR_HOST_TEST

#define SYS_READ           3
#define SYS_WRITE          4
#define SYS_OPEN           5
#define SYS_CLOSE          6
#define SYS_LSEEK          19
#define SYS_GETPID         20
#define SYS_MUNMAP         91
#define SYS_MPROTECT       125
#define SYS_SCHED_YIELD    158
#define SYS_RT_SIGACTION   174
#define SYS_MMAP2          192
#define SYS_GETTID         224
#define SYS_CLOCK_GETTIME  263
#define SYS_TGKILL         268
#define SYS_EXIT_GROUP     248
#define SYS_ARM_CACHEFLUSH 0x000F0002

#define O_RDONLY          0u
#define O_RDWR_SYNC       (2u | 0x101000u)
#define O_WRONLY_APP      0x441u /* O_WRONLY | O_CREAT | O_APPEND */
#define SEEK_END          2u
#define CLOCK_MONOTONIC   1u

extern uint8_t __smod_bss[] __attribute__((visibility("hidden")));
#define ST ((volatile struct hr_state *)(void *)__smod_bss)

static inline int32_t sys0(int32_t n) {
    register uint32_t r7 __asm__("r7") = (uint32_t)n;
    register uint32_t r0 __asm__("r0");
    __asm__ volatile("svc #0" : "=r"(r0) : "r"(r7) : "memory");
    return (int32_t)r0;
}

static inline int32_t sys1(int32_t n, uint32_t a) {
    register uint32_t r7 __asm__("r7") = (uint32_t)n;
    register uint32_t r0 __asm__("r0") = a;
    __asm__ volatile("svc #0" : "+r"(r0) : "r"(r7) : "memory");
    return (int32_t)r0;
}

static inline int32_t sys3(int32_t n, uint32_t a, uint32_t b, uint32_t c) {
    register uint32_t r7 __asm__("r7") = (uint32_t)n;
    register uint32_t r0 __asm__("r0") = a;
    register uint32_t r1 __asm__("r1") = b;
    register uint32_t r2 __asm__("r2") = c;
    __asm__ volatile("svc #0" : "+r"(r0) : "r"(r7), "r"(r1), "r"(r2) : "memory");
    return (int32_t)r0;
}

static inline int32_t sys6(int32_t n, uint32_t a, uint32_t b, uint32_t c,
                           uint32_t d, uint32_t e, uint32_t f) {
    register uint32_t r7 __asm__("r7") = (uint32_t)n;
    register uint32_t r0 __asm__("r0") = a;
    register uint32_t r1 __asm__("r1") = b;
    register uint32_t r2 __asm__("r2") = c;
    register uint32_t r3 __asm__("r3") = d;
    register uint32_t r4 __asm__("r4") = e;
    register uint32_t r5 __asm__("r5") = f;
    __asm__ volatile("svc #0" : "+r"(r0) : "r"(r7), "r"(r1), "r"(r2), "r"(r3), "r"(r4), "r"(r5) : "memory");
    return (int32_t)r0;
}

static inline void dmb_ish(void) { __asm__ volatile("dmb ish" ::: "memory"); }
static inline void dsb_sy(void)  { __asm__ volatile("dsb"     ::: "memory"); }
static inline void isb_sy(void)  { __asm__ volatile("isb"     ::: "memory"); }

static int is_err(int32_t r) { return (uint32_t)r >= (uint32_t)(-4095); }

static uint32_t hr_gettid(void) {
    return (uint32_t)sys0(SYS_GETTID);
}

static int32_t hr_open_ro(const char *path) {
    return sys3(SYS_OPEN, (uint32_t)(uintptr_t)path, O_RDONLY, 0u);
}

static int32_t hr_open_devmem(void) {
    return sys3(SYS_OPEN, (uint32_t)(uintptr_t)"/dev/mem", O_RDWR_SYNC, 0u);
}

static int32_t hr_read(int32_t fd, void *buf, uint32_t len) {
    return sys3(SYS_READ, (uint32_t)fd, (uint32_t)(uintptr_t)buf, len);
}

static void hr_close(int32_t fd) {
    (void)sys1(SYS_CLOSE, (uint32_t)fd);
}

static volatile uint8_t *hr_mmap_pa(int32_t fd, uint32_t pa, int rw) {
    int32_t p = sys6(SYS_MMAP2, 0u, PAGE_SIZE_4K, rw ? PROT_RW : PROT_R,
                     MAP_SHARED, (uint32_t)fd, pa >> 12);
    return is_err(p) ? (volatile uint8_t *)0 : (volatile uint8_t *)(uintptr_t)(uint32_t)p;
}

static void hr_munmap_pa(const volatile void *p) {
    if (p) (void)sys3(SYS_MUNMAP, (uint32_t)(uintptr_t)p, PAGE_SIZE_4K, 0u);
}

static int32_t hr_mprotect(uintptr_t addr, uint32_t len, uint32_t prot) {
    return sys3(SYS_MPROTECT, (uint32_t)addr, len, prot);
}

static void hr_cacheflush(uintptr_t start, uintptr_t end) {
    (void)sys3(SYS_ARM_CACHEFLUSH, (uint32_t)start, (uint32_t)end, 0u);
}

static void hr_log_append(const char *buf, uint32_t len) {
    int32_t fd = sys3(SYS_OPEN, (uint32_t)(uintptr_t)"/tmp_bt/mods/hevc_rec.log", O_WRONLY_APP, 0644u);
    if (fd < 0) return;
    int32_t sz = sys3(SYS_LSEEK, (uint32_t)fd, 0u, SEEK_END);
    if (sz >= 0 && (uint32_t)sz + len <= HR_LOG_MAX_BYTES) {
        (void)sys3(SYS_WRITE, (uint32_t)fd, (uint32_t)(uintptr_t)buf, len);
    }
    (void)sys1(SYS_CLOSE, (uint32_t)fd);
}

static void hr_yield(void) {
    (void)sys1(SYS_SCHED_YIELD, 0u);
}

static uint32_t hr_now_ms(void) {
    struct hr_timespec ts;
    ts.tv_sec = 0;
    ts.tv_nsec = 0;
    if (sys3(SYS_CLOCK_GETTIME, CLOCK_MONOTONIC, (uint32_t)(uintptr_t)&ts, 0u) != 0) {
        return 0u;
    }
    return (uint32_t)ts.tv_sec * 1000u + (uint32_t)ts.tv_nsec / 1000000u;
}

static inline uintptr_t hr_make_thumb(uintptr_t addr) {
    return addr | 1u;
}

#else

/* Host test harness hooks supplied by tools/diagnostics/test_hevc_rec_offline.py */
extern volatile struct hr_state *hr_host_state(void);
#define ST (hr_host_state())

extern int32_t  hr_host_open_ro(const char *path);
extern int32_t  hr_host_open_devmem(void);
extern int32_t  hr_host_read(int32_t fd, void *buf, uint32_t len);
extern void     hr_host_close(int32_t fd);
extern volatile uint8_t *hr_host_mmap_pa(int32_t fd, uint32_t pa, int rw);
extern void     hr_host_munmap_pa(const volatile void *p);
extern int32_t  hr_host_mprotect(uintptr_t addr, uint32_t len, uint32_t prot);
extern void     hr_host_cacheflush(uintptr_t start, uintptr_t end);
extern int32_t  hr_host_rt_sigaction(int sig, const struct hr_ksigaction *act, struct hr_ksigaction *oact);
extern void     hr_host_reraise_self(int sig);
extern void     hr_host_log_append(const char *buf, uint32_t len);
extern void     hr_host_yield(void);
extern uint32_t hr_host_now_ms(void);
extern int      hr_host_resolve_real(uintptr_t obj_base, uintptr_t mpr_base,
                                     fn_pre_rec_t *out_pre, fn_enter_rec_t *out_ent,
                                     fn_rec_start_t *out_rs, fn_rec_stop_t *out_rstop,
                                     fn_exit_rec_t *out_exitrec, fn_post_stop_t *out_poststop);
extern uint32_t hr_host_gettid(void);
extern void     hr_host_osd_notify(int ev);

static inline uint32_t hr_gettid(void) { return hr_host_gettid(); }
static inline void dmb_ish(void) { __atomic_thread_fence(__ATOMIC_SEQ_CST); }
static inline void dsb_sy(void)  { __atomic_thread_fence(__ATOMIC_SEQ_CST); }
static inline void isb_sy(void)  { __atomic_thread_fence(__ATOMIC_SEQ_CST); }
static int is_err(int32_t r)     { return r < 0; }

#define hr_open_ro      hr_host_open_ro
#define hr_open_devmem  hr_host_open_devmem
#define hr_read         hr_host_read
#define hr_close        hr_host_close
#define hr_mmap_pa      hr_host_mmap_pa
#define hr_munmap_pa    hr_host_munmap_pa
#define hr_mprotect     hr_host_mprotect
#define hr_cacheflush   hr_host_cacheflush
#define hr_rt_sigaction hr_host_rt_sigaction
#define hr_reraise_self hr_host_reraise_self
#define hr_log_append   hr_host_log_append
#define hr_yield        hr_host_yield
#define hr_now_ms       hr_host_now_ms

#endif

/* Compact zero-libc string builder */
struct hr_lbuf {
    char     b[200];
    uint32_t n;
};

static void lb_ch(struct hr_lbuf *lb, char c) {
    if (lb->n < sizeof(lb->b)) lb->b[lb->n++] = c;
}

static void lb_str(struct hr_lbuf *lb, const char *s) {
    if (!s) s = "(null)";
    while (*s) lb_ch(lb, *s++);
}

static void lb_hex32(struct hr_lbuf *lb, uint32_t v) {
    for (int i = 28; i >= 0; i -= 4) {
        uint32_t d = (v >> i) & 0xFu;
        lb_ch(lb, (char)(d < 10u ? ('0' + d) : ('a' + (d - 10u))));
    }
}

static void lb_hex8(struct hr_lbuf *lb, uint32_t v) {
    uint32_t hi = (v >> 4) & 0xFu;
    uint32_t lo = v & 0xFu;
    lb_ch(lb, (char)(hi < 10u ? ('0' + hi) : ('a' + (hi - 10u))));
    lb_ch(lb, (char)(lo < 10u ? ('0' + lo) : ('a' + (lo - 10u))));
}

static void lb_flush(struct hr_lbuf *lb) {
    lb_ch(lb, '\n');
    hr_log_append(lb->b, lb->n);
    lb->n = 0u;
}

static uint32_t hr_eff_recq(volatile struct hr_state *st) {
    uint32_t q = (uint32_t)__atomic_load_n(&st->last_recq, __ATOMIC_ACQUIRE);
    if (q == HEVC_LPCM_RECQ_60M || q == HEVC_LPCM_RECQ_100M) return q;
    return (st->cfg_bitrate == 4u || st->cfg_bitrate == 5u)
        ? HEVC_LPCM_RECQ_100M : HEVC_LPCM_RECQ_60M;
}

static uint32_t hr_sel_prof_idx(uint32_t cfg_bitrate, uint32_t recq) {
    int is100 = (recq == HEVC_LPCM_RECQ_100M);
    switch (cfg_bitrate) {
    case 0u: return is100 ? 2u : 1u;
    case 1u: return 0u;
    case 2u: return 1u;
    case 3u: return 2u;
    case 4u: return 3u;
    case 5u: return 4u;
    default: return is100 ? 2u : 1u;
    }
}

/* Thread-safe OSD message publisher (safe from any worker thread or signal handler!) */
static void hr_osd_publish(volatile struct hr_state *st,
                           const char *l1, uint32_t n1,
                           const char *l2, uint32_t n2,
                           int is_crash) {
    if (st->magic != HR_STATE_MAGIC) return;
    if (!is_crash && __atomic_load_n(&st->osd_is_crash, __ATOMIC_ACQUIRE) != 0u) {
        return; /* Once a crash is latched, never overwrite it with routine status */
    }
    if (l1 != (const char *)0) {
        uint32_t lim = n1 < 95u ? n1 : 95u;
        for (uint32_t i = 0u; i < lim; i++) st->osd_line1[i] = l1[i];
        st->osd_line1[lim] = '\0';
    }
    if (l2 != (const char *)0) {
        uint32_t lim = n2 < 95u ? n2 : 95u;
        for (uint32_t i = 0u; i < lim; i++) st->osd_line2[i] = l2[i];
        st->osd_line2[lim] = '\0';
    }
    if (is_crash) {
        __atomic_store_n(&st->osd_is_crash, 1u, __ATOMIC_RELEASE);
    }
    /* v0.20: OSD Banner Off (cfg_osd==0) is zero-UI-intrusion. Never force a banner
     * when Off: crash diagnostics still latch to osd_line1/2 + hevc_rec.log. */
    {
        uint32_t en = __atomic_load_n(&st->enabled, __ATOMIC_ACQUIRE);
        st->osd_visible = (en != 0u && st->cfg_osd != 0u && st->osd_attached != 0u) ? 1u : 0u;
    }
    (void)__atomic_add_fetch(&st->osd_seq, 1u, __ATOMIC_RELEASE);
}

static void hr_osd_set_status_line1(volatile struct hr_state *st) {
    struct hr_lbuf l1;
    l1.n = 0u;
    lb_str(&l1, "H265 v0.23 m="); lb_hex8(&l1, st->cfg_mode);
    lb_str(&l1, " t=");
    if (st->cfg_target == HR_TARGET_4K_ONLY) {
        lb_str(&l1, "4K");
    } else if (st->cfg_target == HR_TARGET_HD_ONLY) {
        lb_str(&l1, "HD");
    } else {
        lb_str(&l1, "4K+HD");
    }
    lb_str(&l1, " br=");
    if (st->cfg_bitrate == 0u) {
        if (hr_eff_recq(st) == HEVC_LPCM_RECQ_100M) {
            lb_str(&l1, "A100>60");
        } else {
            lb_str(&l1, "A60>45");
        }
    } else if (st->cfg_bitrate == 1u) {
        lb_str(&l1, "40M");
    } else if (st->cfg_bitrate == 2u) {
        lb_str(&l1, "45M");
    } else if (st->cfg_bitrate == 3u) {
        lb_str(&l1, "60M");
    } else if (st->cfg_bitrate == 4u) {
        lb_str(&l1, "75M");
    } else {
        lb_str(&l1, "100M");
    }
    lb_str(&l1, " hd=");
    if (st->cfg_hd_rate == HR_HD_RATE_25M) {
        lb_str(&l1, "25M");
    } else if (st->cfg_hd_rate == HR_HD_RATE_35M) {
        lb_str(&l1, "35M");
    } else if (st->cfg_hd_rate == HR_HD_RATE_75M) {
        lb_str(&l1, "75M");
    } else if (st->cfg_hd_rate == HR_HD_RATE_100M) {
        lb_str(&l1, "100M");
    } else {
        lb_str(&l1, "50M");
    }
    lb_str(&l1, " 8b");
    hr_osd_publish(st, l1.b, l1.n, (const char *)0, 0u, 0);
}

static void hr_osd_set_line2(volatile struct hr_state *st, const char *s, uint32_t n) {
    hr_osd_publish(st, (const char *)0, 0u, s, n, 0);
}

/* ---- Sony Native 60 Hz UI-Thread OSD Banner (verified libObj.so Widget/Layer/Label) ---- */
static int hr_osd_on_ui_thread(volatile struct hr_state *st) {
    uint32_t ui = __atomic_load_n(&st->osd_tid, __ATOMIC_ACQUIRE);
    return (ui == 0u) || (hr_gettid() == ui);
}

#ifndef HR_HOST_TEST

static void hr_zero_bytes(volatile void *dst, uint32_t n) {
    volatile uint8_t *p = (volatile uint8_t *)dst;
    for (uint32_t i = 0u; i < n; i++) p[i] = 0u;
}

static void hr_copy_bytes(volatile void *dst, const volatile void *src, uint32_t n) {
    volatile uint8_t *d = (volatile uint8_t *)dst;
    const volatile uint8_t *s = (const volatile uint8_t *)src;
    for (uint32_t i = 0u; i < n; i++) d[i] = s[i];
}

static void hr_osd_apply_draw(volatile struct hr_state *st) {
    if (!st->osd_attached) {
        st->osd_visible = 0u;
        return;
    }
    /* v0.20: UI widget access is strictly restricted to the UI thread. */
    if (!hr_osd_on_ui_thread(st)) return;
    uintptr_t ob = st->obj_base;
    uint32_t seq = __atomic_load_n(&st->osd_seq, __ATOMIC_ACQUIRE);
    uint32_t crash = __atomic_load_n(&st->osd_is_crash, __ATOMIC_ACQUIRE);
    uint32_t enabled = __atomic_load_n(&st->enabled, __ATOMIC_ACQUIRE);
    uint32_t want_show = (enabled != 0u && st->cfg_osd != 0u) ? 1u : 0u;
    uint32_t was_visible = st->osd_visible;

    if (!want_show) {
        if (was_visible != 0u && st->osd_layer) {
            ((ui_bool_fn)(ob + OFF_OBJ_LAYER_SET_ACTIVE))(st->osd_layer, 0);
        }
        st->osd_visible = 0u;
        return;
    }

    if (seq != st->osd_drawn_seq || was_visible == 0u) {
        for (uint32_t i = 0u; i < 95u; i++) {
            char c = st->osd_line1[i];
            st->osd_drawn1[i] = c;
            if (c == '\0') break;
        }
        st->osd_drawn1[95] = '\0';
        for (uint32_t i = 0u; i < 95u; i++) {
            char c = st->osd_line2[i];
            st->osd_drawn2[i] = c;
            if (c == '\0') break;
        }
        st->osd_drawn2[95] = '\0';
        st->osd_drawn_seq = seq;

        static const uint8_t C_BG_NORM[4]  = {  8,  12,  18, 224};
        static const uint8_t C_BG_CRASH[4] = {160,  10,  10, 245};
        ((ui_color_fn)(ob + OFF_OBJ_PANEL_SET_COLOR))(
            (void *)st->osd_panel, crash ? C_BG_CRASH : C_BG_NORM);
        ((ui_text_fn)(ob + OFF_OBJ_LABEL_SET_TEXT))(
            (void *)st->osd_label1, (const char *)st->osd_drawn1);
        ((ui_text_fn)(ob + OFF_OBJ_LABEL_SET_TEXT))(
            (void *)st->osd_label2, (const char *)st->osd_drawn2);

        /* v0.20: never raise layer z-order above Sony warning dialogs. */
        if (st->osd_layer) {
            ((ui_bool_fn)(ob + OFF_OBJ_LAYER_SET_ACTIVE))(st->osd_layer, 1);
        }
    }
    st->osd_visible = 1u;
}

static void hr_osd_tick(void *self) {
    volatile struct hr_state *st = ST;
    if (st->magic != HR_STATE_MAGIC || !st->osd_attached) return;
    if (self != (void *)st->osd_ticker) return;
    if (!hr_osd_on_ui_thread(st)) return;
    st->osd_ticks++;
    hr_osd_apply_draw(st);
}

static void hr_osd_destroy_layer(uintptr_t ob, void *sys, uint32_t id) {
    if (!sys || !id) return;
    if (((ui_layer_fn)(ob + OFF_OBJ_WS_GET_LAYER))(sys, &id)) {
        ((ui_layer_fn)(ob + OFF_OBJ_WS_DESTROY_LAYER))(sys, &id);
    }
}

static int hr_osd_init_label(uintptr_t ob, void *buf, uint32_t layer_id, uint32_t y_f32, const uint8_t *tint) {
    hr_zero_bytes(buf, OSD_LABEL_BYTES);
    ((ui_ctor_fn)(ob + OFF_OBJ_LABEL_CTOR))(buf);
    uint32_t attrs[6] = {
        OSD_FONT_CJK, 0x0207a00fu, 0x0207a000u, OSD_HALIGN_LEFT, 0x02076002u, 0xffffffffu
    };
    hr_copy_bytes((uint8_t *)buf + 0x2b4u, attrs, sizeof(attrs));
    ((ui_u32_fn)(ob + OFF_OBJ_LABEL_SET_FONT))(buf, OSD_FONT_CJK);
    if (!*(void *const *)((const uint8_t *)buf + 0x1f4u)) {
        attrs[0] = OSD_FONT_ENGLISH;
        hr_copy_bytes((uint8_t *)buf + 0x2b4u, attrs, sizeof(attrs));
        ((ui_u32_fn)(ob + OFF_OBJ_LABEL_SET_FONT))(buf, OSD_FONT_ENGLISH);
    }
    ((ui_u32_fn)(ob + OFF_OBJ_LABEL_SET_HALIGN))(buf, OSD_HALIGN_LEFT);
    ((ui_u32_fn)(ob + OFF_OBJ_LABEL_SET_VALIGN))(buf, 1u);
    if (!*(void *const *)((const uint8_t *)buf + 0x1f4u)) return -1;
    ((ui_layer_id_fn)(ob + OFF_OBJ_WIDGET_SET_LAYER))(buf, &layer_id);

    const uint32_t pos[2] = { F32_10, y_f32 };
    const uint32_t sc[2]  = { F32_0P625, F32_0P625 };
    ((ui_vec2_fn)(ob + OFF_OBJ_WIDGET_SET_POS))(buf, pos);
    ((ui_size_fn)(ob + OFF_OBJ_LABEL_SET_SIZE))(buf, F32_992, F32_48);
    ((ui_vec2_fn)(ob + OFF_OBJ_WIDGET_SET_SCALE))(buf, sc);
    ((ui_color_fn)(ob + OFF_OBJ_WIDGET_SET_COLOR))(buf, tint);
    return 0;
}

static int hr_osd_init(volatile struct hr_state *st) {
    if (st->osd_attached) return 0;
    uintptr_t ob = st->obj_base;
    if (!ob || ob + OFF_OBJ_ID_GEN + 4u > st->obj_rx_hi) {
        st->osd_init_rc = -1;
        return -1;
    }
    /* Guard WidgetSystem::s_instance GOT slot against uninitialized test environments */
    if (!st->obj_rw_lo || ob + GOT_OBJ_WS_INST_OFF + sizeof(uintptr_t) > st->obj_rw_hi) {
        st->osd_init_rc = -2;
        return -2;
    }
    uintptr_t ws_ptr_addr = *(const volatile uintptr_t *)(ob + GOT_OBJ_WS_INST_OFF);
    if (ws_ptr_addr < 0x10000u) {
        st->osd_init_rc = -3;
        return -3;
    }
    void *sys = ((ui_ws_inst_fn)(ob + OFF_OBJ_WS_GET_INSTANCE))();
    if ((uintptr_t)sys < 0x10000u) {
        st->osd_init_rc = -4;
        return -4;
    }

    st->osd_sys = sys;
    st->osd_tid = hr_gettid();
    st->osd_ticks = 0u;
    st->osd_drawn_seq = 0u;

    uint32_t lid = ((ui_id_fn)(ob + OFF_OBJ_ID_GEN))("A7C_HEVC_OSD_V8");
    st->osd_layer_id = lid;
    hr_osd_destroy_layer(ob, sys, lid);
    void *layer = ((ui_layer_fn)(ob + OFF_OBJ_WS_CREATE_LAYER))(sys, &lid);
    if (!layer) {
        st->osd_init_rc = -5;
        return -5;
    }
    st->osd_layer = layer;
    ((ui_bool_fn)(ob + OFF_OBJ_LAYER_SET_ACTIVE))(layer, 0);
    ((ui_bool_fn)(ob + OFF_OBJ_LAYER_SET_CLEAR))(layer, 1);

    /* Top background bar */
    hr_zero_bytes(st->osd_panel, OSD_PANEL_BYTES);
    ((ui_ctor_fn)(ob + OFF_OBJ_PANEL_CTOR))((void *)st->osd_panel);
    ((ui_layer_id_fn)(ob + OFF_OBJ_WIDGET_SET_LAYER))((void *)st->osd_panel, &lid);
    {
        const uint32_t ppos[2] = { F32_4, F32_4 };
        static const uint8_t C_BG_INIT[4]   = {   8,  12,  18, 224 };
        static const uint8_t C_EDGE_INIT[4] = { 255, 220,  40, 220 };
        ((ui_vec2_fn)(ob + OFF_OBJ_WIDGET_SET_POS))((void *)st->osd_panel, ppos);
        ((ui_size_fn)(ob + OFF_OBJ_PANEL_SET_SIZE))((void *)st->osd_panel, F32_632, F32_64);
        ((ui_color_fn)(ob + OFF_OBJ_PANEL_SET_COLOR))((void *)st->osd_panel, C_BG_INIT);
        ((ui_size_fn)(ob + OFF_OBJ_PANEL_SET_ESIZE))((void *)st->osd_panel, F32_1, F32_1);
        ((ui_color_fn)(ob + OFF_OBJ_PANEL_SET_ECOLOR))((void *)st->osd_panel, C_EDGE_INIT);
    }

    /* 2 crisp ASCII labels: Yellow line 1, White line 2 */
    static const uint8_t C_YELLOW[4] = { 255, 240,  40, 255 };
    static const uint8_t C_WHITE[4]  = { 248, 250, 252, 255 };
    if (hr_osd_init_label(ob, (void *)st->osd_label1, lid, F32_6, C_YELLOW) != 0) {
        ((ui_unary_fn)(ob + OFF_OBJ_PANEL_DTOR))((void *)st->osd_panel);
        hr_osd_destroy_layer(ob, sys, lid);
        st->osd_layer = (void *)0;
        st->osd_init_rc = -6;
        return -6;
    }
    if (hr_osd_init_label(ob, (void *)st->osd_label2, lid, F32_36, C_WHITE) != 0) {
        ((ui_unary_fn)(ob + OFF_OBJ_LABEL_DTOR))((void *)st->osd_label1);
        ((ui_unary_fn)(ob + OFF_OBJ_PANEL_DTOR))((void *)st->osd_panel);
        hr_osd_destroy_layer(ob, sys, lid);
        st->osd_layer = (void *)0;
        st->osd_init_rc = -7;
        return -7;
    }

    /* 60 Hz UI-thread ticker widget (vtable slot [32] == onAnimate) */
    hr_zero_bytes(st->osd_ticker, OSD_PANEL_BYTES);
    ((ui_ctor_fn)(ob + OFF_OBJ_WIDGET_CTOR))((void *)st->osd_ticker);
    uintptr_t *orig_vt = *(uintptr_t *const *)st->osd_ticker;
    if (!orig_vt || orig_vt[32] != (ob + OFF_OBJ_WGT_ON_ANIMATE)) {
        ((ui_unary_fn)(ob + OFF_OBJ_WIDGET_DTOR))((void *)st->osd_ticker);
        ((ui_unary_fn)(ob + OFF_OBJ_LABEL_DTOR))((void *)st->osd_label2);
        ((ui_unary_fn)(ob + OFF_OBJ_LABEL_DTOR))((void *)st->osd_label1);
        ((ui_unary_fn)(ob + OFF_OBJ_PANEL_DTOR))((void *)st->osd_panel);
        hr_osd_destroy_layer(ob, sys, lid);
        st->osd_layer = (void *)0;
        st->osd_init_rc = -8;
        return -8;
    }
    st->osd_orig_vptr = (uintptr_t)orig_vt;
    hr_copy_bytes(st->osd_vtable, orig_vt - 2, sizeof(st->osd_vtable));
    st->osd_vtable[34] = (uintptr_t)&hr_osd_tick;
    *(uintptr_t **)st->osd_ticker = (uintptr_t *)st->osd_vtable + 2;

    uint32_t tlid = ((ui_id_fn)(ob + OFF_OBJ_ID_GEN))("A7C_HEVC_TICK_V8");
    st->osd_tlayer_id = tlid;
    hr_osd_destroy_layer(ob, sys, tlid);
    void *tlayer = ((ui_layer_fn)(ob + OFF_OBJ_WS_CREATE_LAYER))(sys, &tlid);
    if (!tlayer) {
        *(uintptr_t **)st->osd_ticker = (uintptr_t *)st->osd_orig_vptr;
        ((ui_unary_fn)(ob + OFF_OBJ_WIDGET_DTOR))((void *)st->osd_ticker);
        ((ui_unary_fn)(ob + OFF_OBJ_LABEL_DTOR))((void *)st->osd_label2);
        ((ui_unary_fn)(ob + OFF_OBJ_LABEL_DTOR))((void *)st->osd_label1);
        ((ui_unary_fn)(ob + OFF_OBJ_PANEL_DTOR))((void *)st->osd_panel);
        hr_osd_destroy_layer(ob, sys, lid);
        st->osd_layer = (void *)0;
        st->osd_init_rc = -9;
        return -9;
    }
    st->osd_tlayer = tlayer;
    ((ui_bool_fn)(ob + OFF_OBJ_LAYER_SET_CLEAR))(tlayer, 0);
    ((ui_layer_id_fn)(ob + OFF_OBJ_WIDGET_SET_LAYER))((void *)st->osd_ticker, &tlid);
    ((ui_bool_fn)(ob + OFF_OBJ_LAYER_SET_ACTIVE))(tlayer, 1);

    st->osd_attached = 1u;
    ((ui_bool_fn)(ob + OFF_OBJ_WGT_SET_ANIMATE))((void *)st->osd_ticker, 1);
    /* v0.20: leave overlay layer hidden until user opted OSD On; never raise above dialogs. */
    ((ui_bool_fn)(ob + OFF_OBJ_LAYER_SET_ACTIVE))(layer, 0);
    st->osd_visible = 0u;
    st->osd_init_rc = 0;
    return 0;
}

static void hr_osd_teardown(volatile struct hr_state *st) {
    if (!st->osd_attached) return;
    if (!hr_osd_on_ui_thread(st)) return;
    uintptr_t ob = st->obj_base;
    if (st->osd_layer) ((ui_bool_fn)(ob + OFF_OBJ_LAYER_SET_ACTIVE))(st->osd_layer, 0);
    if (st->osd_tlayer) ((ui_bool_fn)(ob + OFF_OBJ_LAYER_SET_ACTIVE))(st->osd_tlayer, 0);
    ((ui_bool_fn)(ob + OFF_OBJ_WGT_SET_ANIMATE))((void *)st->osd_ticker, 0);
    ((ui_unary_fn)(ob + OFF_OBJ_LABEL_DTOR))((void *)st->osd_label2);
    ((ui_unary_fn)(ob + OFF_OBJ_LABEL_DTOR))((void *)st->osd_label1);
    ((ui_unary_fn)(ob + OFF_OBJ_PANEL_DTOR))((void *)st->osd_panel);
    if (st->osd_orig_vptr) *(uintptr_t **)st->osd_ticker = (uintptr_t *)st->osd_orig_vptr;
    ((ui_unary_fn)(ob + OFF_OBJ_WIDGET_DTOR))((void *)st->osd_ticker);
    hr_osd_destroy_layer(ob, st->osd_sys, st->osd_layer_id);
    hr_osd_destroy_layer(ob, st->osd_sys, st->osd_tlayer_id);
    st->osd_attached = 0u;
    st->osd_layer = (void *)0;
    st->osd_tlayer = (void *)0;
}

#else
static int hr_osd_init(volatile struct hr_state *st) {
    hr_host_osd_notify(1);
    st->osd_attached = 1u;
    st->osd_tid = hr_gettid();
    st->osd_init_rc = 0;
    return 0;
}
static void hr_osd_apply_draw(volatile struct hr_state *st) {
    hr_host_osd_notify(3);
    if (!st->osd_attached) { st->osd_visible = 0u; return; }
    if (!hr_osd_on_ui_thread(st)) return;
    uint32_t en = __atomic_load_n(&st->enabled, __ATOMIC_ACQUIRE);
    st->osd_visible = (st->cfg_osd != 0u && en != 0u) ? 1u : 0u;
}
static void hr_osd_teardown(volatile struct hr_state *st) {
    if (!st->osd_attached) return;
    if (!hr_osd_on_ui_thread(st)) return;
    hr_host_osd_notify(2);
    st->osd_attached = 0u;
    st->osd_visible = 0u;
}
#endif

static int sig_eq(const void *addr, const uint8_t *sig, uint32_t n) {
    const volatile uint8_t *p = (const volatile uint8_t *)addr;
    for (uint32_t i = 0u; i < n; i++) {
        if (p[i] != sig[i]) return 0;
    }
    return 1;
}

static int str_contains(const char *s, uint32_t slen, const char *needle) {
    uint32_t nlen = 0u;
    while (needle[nlen] != '\0') nlen++;
    if (nlen == 0u || slen < nlen) return 0;
    for (uint32_t i = 0u; i <= slen - nlen; i++) {
        uint32_t j = 0u;
        while (j < nlen && s[i + j] == needle[j]) j++;
        if (j == nlen) return 1;
    }
    return 0;
}

static uint32_t parse_hex(const char *s, uint32_t maxn, uintptr_t *out) {
    uintptr_t v = 0u;
    uint32_t i = 0u;
    while (i < maxn) {
        char c = s[i];
        uintptr_t d;
        if (c >= '0' && c <= '9') d = (uintptr_t)(c - '0');
        else if (c >= 'a' && c <= 'f') d = (uintptr_t)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') d = (uintptr_t)(c - 'A' + 10);
        else break;
        v = (v << 4) | d;
        i++;
    }
    *out = v;
    return i;
}

static int check_firmware_version(void) {
    static const char expected[20] = "39119_05.2021111501";
    char buf[32];
    int32_t fd = hr_open_ro("/version.txt");
    if (fd < 0) return 0;
    int32_t n = hr_read(fd, buf, sizeof(buf));
    hr_close(fd);
    if (n < 19) return 0;
    for (uint32_t i = 0u; i < 19u; i++) {
        if (buf[i] != expected[i]) return 0;
    }
    return 1;
}

static void parse_maps_line(volatile struct hr_state *st, const char *line, uint32_t len) {
    uintptr_t lo = 0u, hi = 0u, foff = 0u;
    uint32_t pos = parse_hex(line, len, &lo);
    if (pos == 0u || pos >= len || line[pos] != '-') return;
    pos++;
    uint32_t n2 = parse_hex(line + pos, len - pos, &hi);
    if (n2 == 0u || pos + n2 + 5u >= len) return;
    pos += n2;
    if (line[pos] != ' ') return;
    pos++;
    char perm_r = line[pos];
    char perm_w = line[pos + 1u];
    char perm_x = line[pos + 2u];
    pos += 4u;
    while (pos < len && line[pos] == ' ') pos++;
    (void)parse_hex(line + pos, len - pos, &foff);

    if (str_contains(line, len, "libObj.so")) {
        if (perm_r == 'r' && perm_x == 'x') {
            if (foff == 0u && st->obj_base == 0u) {
                st->obj_base = lo;
                st->obj_rx_hi = hi;
            } else if (st->obj_base != 0u && lo == st->obj_rx_hi) {
                st->obj_rx_hi = hi;
            }
        } else if (perm_r == 'r' && perm_w == 'w' && perm_x == '-') {
            if (st->obj_base != 0u) {
                uintptr_t g1 = st->obj_base + GOT_OBJ_PRERECSTART_OFF;
                uintptr_t g2 = st->obj_base + GOT_OBJ_ENTERREC_OFF;
                uintptr_t g3 = st->obj_base + GOT_OBJ_RECSTART_OFF;
                uintptr_t g4 = st->obj_base + GOT_OBJ_SETRECQ_OFF;
                if (g1 >= lo && g1 + sizeof(uintptr_t) <= hi &&
                    g2 >= lo && g2 + sizeof(uintptr_t) <= hi &&
                    g3 >= lo && g3 + sizeof(uintptr_t) <= hi &&
                    g4 >= lo && g4 + sizeof(uintptr_t) <= hi) {
                    st->obj_rw_lo = lo;
                    st->obj_rw_hi = hi;
                }
            }
        }
    } else if (str_contains(line, len, "libmpr.so")) {
        if (perm_r == 'r' && perm_x == 'x') {
            if (foff == 0u && st->mpr_base == 0u) {
                st->mpr_base = lo;
                st->mpr_rx_hi = hi;
            } else if (st->mpr_base != 0u && lo == st->mpr_rx_hi) {
                st->mpr_rx_hi = hi;
            }
        } else if (perm_r == 'r' && perm_w == 'w' && perm_x == '-' && st->mpr_base != 0u) {
            if (st->mpr_rw_lo == 0u) st->mpr_rw_lo = lo;
            if (hi > st->mpr_rw_hi) st->mpr_rw_hi = hi;
        }
    } else if (perm_r == 'r' && perm_w == 'w' && perm_x == '-' &&
               st->mpr_rw_hi != 0u && lo == st->mpr_rw_hi) {
        st->mpr_rw_hi = hi;
    }
}

static int scan_proc_maps(volatile struct hr_state *st) {
    int32_t fd = hr_open_ro("/proc/self/maps");
    if (fd < 0) return -1;
    st->obj_base = 0u;
    st->obj_rx_hi = 0u;
    st->obj_rw_lo = 0u;
    st->obj_rw_hi = 0u;
    st->mpr_base = 0u;
    st->mpr_rx_hi = 0u;
    st->mpr_rw_lo = 0u;
    st->mpr_rw_hi = 0u;

    uint32_t llen = 0u;
    int32_t n;
    while ((n = hr_read(fd, (void *)st->chunk, sizeof(st->chunk))) > 0) {
        for (int32_t i = 0; i < n; i++) {
            char c = st->chunk[i];
            if (c == '\n') {
                if (llen > 0u) {
                    parse_maps_line(st, (const char *)st->line, llen);
                    llen = 0u;
                }
            } else if (llen + 1u < sizeof(st->line)) {
                st->line[llen++] = c;
            }
        }
    }
    if (llen > 0u) {
        parse_maps_line(st, (const char *)st->line, llen);
    }
    hr_close(fd);

    if (!st->obj_base || !st->obj_rw_lo || !st->obj_rw_hi || !st->mpr_base || !st->mpr_rx_hi) {
        return -2;
    }
    if (st->mpr_base + LIBMPR_EXITREC_OFF + 12u > st->mpr_rx_hi ||
        st->mpr_base + LIBMPR_PRERECSTART_OFF + 12u > st->mpr_rx_hi ||
        st->mpr_base + LIBMPR_POSTRECSTOP_OFF + 12u > st->mpr_rx_hi ||
        st->mpr_base + LIBMPR_RECSTOP_OFF + 12u > st->mpr_rx_hi ||
        st->mpr_base + LIBMPR_RECSTART_OFF + 12u > st->mpr_rx_hi ||
        st->mpr_base + LIBMPR_ENTERREC_OFF + 12u > st->mpr_rx_hi ||
        st->mpr_base + LIBMPR_SETRECQ_OFF + 12u > st->mpr_rx_hi ||
        st->mpr_base + LIBMPR_CB_REG_OFF + 4u > st->mpr_rx_hi ||
        st->mpr_base + LIBMPR_GCI_OFF + 4u > st->mpr_rx_hi ||
        st->mpr_base + LIBMPR_FMT_ENTRY_OFF + 12u > st->mpr_rx_hi ||
        st->mpr_base + LIBMPR_FMT_VAL_OFF + 4u > st->mpr_rx_hi) {
        return -2;
    }
    return 0;
}

/* v0.20: Crash/assert/abort/exit/signal interceptor hooks were removed completely.
 * Camera warnings, errors and popups must never be intercepted, parked or
 * blocked by this mod; all diagnostics stay in the bounded status log. */

/* Patch RecMovieThm (page 0x00589000) + MprLibCore::GetCodecInfoForCodecDrv (page 0x008a3000)
 * XAVC_HEVC fileFormat 0x0f <-> 0x05, plus mp4FileLib_Rec::SetVideoTrackInfo (page 0x00800000)
 * 4K HEVC tbh jump table for recMode 0x32 (90M) & 0x33 (60M).
 * Transitions RX -> RW -> RX + sys_cacheflush (zero RWX).
 */
static int hr_set_cb_text_fmt(volatile struct hr_state *st, int want_safe_avc) {
    if (!st->mpr_base || st->mpr_base + LIBMPR_CB_REG_OFF + 4u > st->mpr_rx_hi ||
        st->mpr_base + LIBMPR_GCI_OFF + 4u > st->mpr_rx_hi ||
        st->mpr_base + LIBMPR_MP4_TBH_ANCH + 16u > st->mpr_rx_hi) {
        return -10;
    }
    const volatile uint16_t *u_anch = (const volatile uint16_t *)(st->mpr_base + LIBMPR_CB_UNREG_ANCH);
    const volatile uint16_t *r_anch = (const volatile uint16_t *)(st->mpr_base + LIBMPR_CB_REG_ANCH);
    const volatile uint16_t *g_anch = (const volatile uint16_t *)(st->mpr_base + LIBMPR_GCI_ANCH);
    const volatile uint16_t *t_anch = (const volatile uint16_t *)(st->mpr_base + LIBMPR_MP4_TBH_ANCH);
    if (u_anch[0] != INSN_UNREG_ANCH0 || u_anch[1] != INSN_UNREG_ANCH1 ||
        r_anch[0] != INSN_REG_ANCH0   || r_anch[1] != INSN_REG_ANCH1   ||
        g_anch[0] != INSN_GCI_ANCH0   || g_anch[1] != INSN_GCI_ANCH1   ||
        g_anch[2] != INSN_GCI_ANCH2   || g_anch[3] != INSN_GCI_ANCH3   ||
        t_anch[0] != INSN_TBH_ANCH0   || t_anch[1] != INSN_TBH_ANCH1   ||
        t_anch[2] != INSN_TBH_ANCH2   || t_anch[3] != INSN_TBH_ANCH3   ||
        t_anch[6] != INSN_TBH_ANCH6) {
        return -11;
    }
    uint16_t cur_u  = u_anch[2];
    uint16_t cur_r  = r_anch[2];
    uint16_t cur_g  = g_anch[4];
    uint16_t cur_32 = t_anch[4];
    uint16_t cur_33 = t_anch[5];
    if ((cur_u  != INSN_UNREG_STOCK   && cur_u  != INSN_UNREG_SAFE)   ||
        (cur_r  != INSN_REG_STOCK     && cur_r  != INSN_REG_SAFE)     ||
        (cur_g  != INSN_GCI_STOCK     && cur_g  != INSN_GCI_SAFE)     ||
        (cur_32 != INSN_TBH_ERR_STOCK && cur_32 != INSN_TBH_32_PATCH) ||
        (cur_33 != INSN_TBH_ERR_STOCK && cur_33 != INSN_TBH_33_PATCH)) {
        return -12;
    }
    uint16_t tgt_u  = want_safe_avc ? INSN_UNREG_SAFE   : INSN_UNREG_STOCK;
    uint16_t tgt_r  = want_safe_avc ? INSN_REG_SAFE     : INSN_REG_STOCK;
    uint16_t tgt_g  = want_safe_avc ? INSN_GCI_SAFE     : INSN_GCI_STOCK;
    uint16_t tgt_32 = want_safe_avc ? INSN_TBH_32_PATCH : INSN_TBH_ERR_STOCK;
    uint16_t tgt_33 = want_safe_avc ? INSN_TBH_33_PATCH : INSN_TBH_ERR_STOCK;
    if (cur_u == tgt_u && cur_r == tgt_r && cur_g == tgt_g &&
        cur_32 == tgt_32 && cur_33 == tgt_33) {
        __atomic_store_n(&st->cb_text_patched, want_safe_avc ? 1u : 0u, __ATOMIC_RELEASE);
        return 0;
    }

    uintptr_t page1 = (st->mpr_base + LIBMPR_CB_UNREG_OFF) & ~(uintptr_t)(PAGE_SIZE_4K - 1u);
    uintptr_t page2 = (st->mpr_base + LIBMPR_GCI_OFF)      & ~(uintptr_t)(PAGE_SIZE_4K - 1u);
    uintptr_t page3 = (st->mpr_base + LIBMPR_MP4_TBH_32_OFF) & ~(uintptr_t)(PAGE_SIZE_4K - 1u);
    if (cur_u != tgt_u || cur_r != tgt_r) {
        if (hr_mprotect(page1, PAGE_SIZE_4K, PROT_RW) != 0) {
            return -13;
        }
        volatile uint16_t *pu = (volatile uint16_t *)(st->mpr_base + LIBMPR_CB_UNREG_OFF);
        volatile uint16_t *pr = (volatile uint16_t *)(st->mpr_base + LIBMPR_CB_REG_OFF);
        *pu = tgt_u;
        *pr = tgt_r;
        dsb_sy();
        int ok1 = (*pu == tgt_u && *pr == tgt_r);
        if (!ok1) {
            *pu = INSN_UNREG_STOCK;
            *pr = INSN_REG_STOCK;
            dsb_sy();
        }
        (void)hr_mprotect(page1, PAGE_SIZE_4K, PROT_RX);
        hr_cacheflush(st->mpr_base + LIBMPR_CB_UNREG_ANCH, st->mpr_base + LIBMPR_CB_REG_OFF + 4u);
        dsb_sy();
        isb_sy();
        if (!ok1) {
            __atomic_store_n(&st->cb_text_patched, 0u, __ATOMIC_RELEASE);
            return -14;
        }
    }

    if (cur_g != tgt_g) {
        if (hr_mprotect(page2, PAGE_SIZE_4K, PROT_RW) != 0) {
            if (want_safe_avc && hr_mprotect(page1, PAGE_SIZE_4K, PROT_RW) == 0) {
                *(volatile uint16_t *)(st->mpr_base + LIBMPR_CB_UNREG_OFF) = INSN_UNREG_STOCK;
                *(volatile uint16_t *)(st->mpr_base + LIBMPR_CB_REG_OFF)   = INSN_REG_STOCK;
                dsb_sy();
                (void)hr_mprotect(page1, PAGE_SIZE_4K, PROT_RX);
                hr_cacheflush(st->mpr_base + LIBMPR_CB_UNREG_ANCH, st->mpr_base + LIBMPR_CB_REG_OFF + 4u);
                dsb_sy();
                isb_sy();
            }
            __atomic_store_n(&st->cb_text_patched, 0u, __ATOMIC_RELEASE);
            return -15;
        }
        volatile uint16_t *pg = (volatile uint16_t *)(st->mpr_base + LIBMPR_GCI_OFF);
        *pg = tgt_g;
        dsb_sy();
        int ok2 = (*pg == tgt_g);
        if (!ok2) {
            *pg = INSN_GCI_STOCK;
            dsb_sy();
        }
        (void)hr_mprotect(page2, PAGE_SIZE_4K, PROT_RX);
        hr_cacheflush(st->mpr_base + LIBMPR_GCI_ANCH, st->mpr_base + LIBMPR_GCI_OFF + 4u);
        dsb_sy();
        isb_sy();
        if (!ok2) {
            __atomic_store_n(&st->cb_text_patched, 0u, __ATOMIC_RELEASE);
            return -16;
        }
    }

    if (cur_32 != tgt_32 || cur_33 != tgt_33) {
        if (hr_mprotect(page3, PAGE_SIZE_4K, PROT_RW) != 0) {
            if (want_safe_avc) {
                if (hr_mprotect(page1, PAGE_SIZE_4K, PROT_RW) == 0) {
                    *(volatile uint16_t *)(st->mpr_base + LIBMPR_CB_UNREG_OFF) = INSN_UNREG_STOCK;
                    *(volatile uint16_t *)(st->mpr_base + LIBMPR_CB_REG_OFF)   = INSN_REG_STOCK;
                    dsb_sy();
                    (void)hr_mprotect(page1, PAGE_SIZE_4K, PROT_RX);
                    hr_cacheflush(st->mpr_base + LIBMPR_CB_UNREG_ANCH, st->mpr_base + LIBMPR_CB_REG_OFF + 4u);
                }
                if (hr_mprotect(page2, PAGE_SIZE_4K, PROT_RW) == 0) {
                    *(volatile uint16_t *)(st->mpr_base + LIBMPR_GCI_OFF) = INSN_GCI_STOCK;
                    dsb_sy();
                    (void)hr_mprotect(page2, PAGE_SIZE_4K, PROT_RX);
                    hr_cacheflush(st->mpr_base + LIBMPR_GCI_ANCH, st->mpr_base + LIBMPR_GCI_OFF + 4u);
                }
                dsb_sy();
                isb_sy();
            }
            __atomic_store_n(&st->cb_text_patched, 0u, __ATOMIC_RELEASE);
            return -17;
        }
        volatile uint16_t *p32 = (volatile uint16_t *)(st->mpr_base + LIBMPR_MP4_TBH_32_OFF);
        volatile uint16_t *p33 = (volatile uint16_t *)(st->mpr_base + LIBMPR_MP4_TBH_33_OFF);
        *p32 = tgt_32;
        *p33 = tgt_33;
        dsb_sy();
        int ok3 = (*p32 == tgt_32 && *p33 == tgt_33);
        if (!ok3) {
            *p32 = INSN_TBH_ERR_STOCK;
            *p33 = INSN_TBH_ERR_STOCK;
            dsb_sy();
        }
        (void)hr_mprotect(page3, PAGE_SIZE_4K, PROT_RX);
        hr_cacheflush(st->mpr_base + LIBMPR_MP4_TBH_ANCH, st->mpr_base + LIBMPR_MP4_TBH_33_OFF + 4u);
        dsb_sy();
        isb_sy();
        if (!ok3) {
            __atomic_store_n(&st->cb_text_patched, 0u, __ATOMIC_RELEASE);
            return -18;
        }
    }

    __atomic_store_n(&st->cb_text_patched, want_safe_avc ? 1u : 0u, __ATOMIC_RELEASE);
    return 0;
}

/* Atomically patch ALL 3 XAVC_HEVC-only libmpr.so fileFormat sites (0x0f <-> 0x05). */
static int hr_set_rodata_fmt(volatile struct hr_state *st, int want_safe_avc) {
    if (!st->mpr_base || st->mpr_base + LIBMPR_FMT_ENTRY_OFF + 12u > st->mpr_rx_hi) {
        st->rodata_rc = -1;
        return -1;
    }
    const volatile uint32_t *ent = (const volatile uint32_t *)(st->mpr_base + LIBMPR_FMT_ENTRY_OFF);
    if (ent[0] != LIBMPR_FMT_ANCHOR_RCT || ent[1] != LIBMPR_FMT_ANCHOR_CT) {
        st->rodata_rc = -2;
        return -2;
    }
    uint32_t cur = ent[2];
    if (cur != LIBMPR_FMT_HEVC_STOCK && cur != LIBMPR_FMT_AVC_SAFE) {
        st->rodata_rc = -3;
        return -3;
    }
    uint32_t target = want_safe_avc ? LIBMPR_FMT_AVC_SAFE : LIBMPR_FMT_HEVC_STOCK;
    if (cur != target) {
        uintptr_t page = (st->mpr_base + LIBMPR_FMT_VAL_OFF) & ~(uintptr_t)(PAGE_SIZE_4K - 1u);
        if (hr_mprotect(page, PAGE_SIZE_4K, PROT_RW) != 0) {
            st->rodata_rc = -4;
            return -4;
        }

        volatile uint32_t *slot = (volatile uint32_t *)(st->mpr_base + LIBMPR_FMT_VAL_OFF);
        *slot = target;
        dsb_sy();
        int ok = (*slot == target);
        if (!ok) {
            *slot = LIBMPR_FMT_HEVC_STOCK;
            dsb_sy();
        }

        (void)hr_mprotect(page, PAGE_SIZE_4K, PROT_RX);
        dsb_sy();
        isb_sy();

        if (!ok) {
            __atomic_store_n(&st->rodata_patched, 0u, __ATOMIC_RELEASE);
            st->rodata_rc = -5;
            return -5;
        }
    }

    int cb_rc = hr_set_cb_text_fmt(st, want_safe_avc);
    if (cb_rc != 0) {
        if (want_safe_avc) {
            uintptr_t page = (st->mpr_base + LIBMPR_FMT_VAL_OFF) & ~(uintptr_t)(PAGE_SIZE_4K - 1u);
            if (hr_mprotect(page, PAGE_SIZE_4K, PROT_RW) == 0) {
                *(volatile uint32_t *)(st->mpr_base + LIBMPR_FMT_VAL_OFF) = LIBMPR_FMT_HEVC_STOCK;
                dsb_sy();
                (void)hr_mprotect(page, PAGE_SIZE_4K, PROT_RX);
                dsb_sy();
                isb_sy();
            }
        }
        __atomic_store_n(&st->rodata_patched, 0u, __ATOMIC_RELEASE);
        st->rodata_rc = cb_rc;
        return cb_rc;
    }

    __atomic_store_n(&st->rodata_patched, want_safe_avc ? 1u : 0u, __ATOMIC_RELEASE);
    st->rodata_rc = 0;
    return 0;
}

/* ---- Exact HevcProbe.mod v1.0 6-step fail-closed RTOS PA 0x03691606 patcher ---- */
static int read_u8_pa(int32_t fd, uint32_t pa, uint8_t *out) {
    const volatile uint8_t *m = hr_mmap_pa(fd, pa & PAGE_MASK_4K, 0);
    if (!m) return -1;
    *out = m[pa & 0xFFFu];
    hr_munmap_pa(m);
    return 0;
}

static int read_u16_pa(int32_t fd, uint32_t pa, uint16_t *out) {
    const volatile uint8_t *m = hr_mmap_pa(fd, pa & PAGE_MASK_4K, 0);
    if (!m) return -1;
    uint32_t off = pa & 0xFFFu;
    *out = (uint16_t)((uint16_t)m[off] | ((uint16_t)m[off + 1u] << 8));
    hr_munmap_pa(m);
    return 0;
}

static int read_u32_pa(int32_t fd, uint32_t pa, uint32_t *out) {
    const volatile uint8_t *m = hr_mmap_pa(fd, pa & PAGE_MASK_4K, 0);
    if (!m) return -1;
    const volatile uint8_t *p = m + (pa & 0xFFFu);
    *out = (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
    hr_munmap_pa(m);
    return 0;
}

static int write_u16_pa_verified(int32_t fd, uint32_t pa, uint16_t val, uint16_t rollback_val) {
    volatile uint8_t *m = hr_mmap_pa(fd, pa & PAGE_MASK_4K, 1);
    if (!m) return -1;
    volatile uint16_t *p = (volatile uint16_t *)(void *)(m + (pa & 0xFFFu));
    if (*p == val) {
        hr_munmap_pa(m);
        return 0;
    }
    *p = val;
    dsb_sy();
    if (*p != val) {
        *p = rollback_val;
        dsb_sy();
        hr_munmap_pa(m);
        return -6;
    }
    hr_munmap_pa(m);
    return 0;
}

static int read_pa_block(int32_t fd, uint32_t pa, uint8_t *out, uint32_t len) {
    uint32_t done = 0u;
    while (done < len) {
        uint32_t cur = pa + done;
        uint32_t off = cur & 0xFFFu;
        uint32_t chunk = len - done;
        if (chunk > PAGE_SIZE_4K - off) chunk = PAGE_SIZE_4K - off;
        const volatile uint8_t *m = hr_mmap_pa(fd, cur & PAGE_MASK_4K, 0);
        if (!m) return -1;
        for (uint32_t i = 0u; i < chunk; i++) out[done + i] = m[off + i];
        hr_munmap_pa(m);
        done += chunk;
    }
    return 0;
}

static int write_pa_block_verified(int32_t fd, uint32_t pa, const uint8_t *src, uint32_t len) {
    uint32_t done = 0u;
    while (done < len) {
        uint32_t cur = pa + done;
        uint32_t off = cur & 0xFFFu;
        uint32_t chunk = len - done;
        if (chunk > PAGE_SIZE_4K - off) chunk = PAGE_SIZE_4K - off;
        volatile uint8_t *m = hr_mmap_pa(fd, cur & PAGE_MASK_4K, 1);
        if (!m) return -1;
        for (uint32_t i = 0u; i < chunk; i++) m[off + i] = src[done + i];
        dsb_sy();
        int ok = 1;
        for (uint32_t i = 0u; i < chunk; i++) {
            if (m[off + i] != src[done + i]) { ok = 0; break; }
        }
        hr_munmap_pa(m);
        if (!ok) return -6;
        done += chunk;
    }
    return 0;
}

static uint32_t blk_rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void blk_wr32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

static void hr_apply_hrd_to_cfg_row(uint8_t *row, const struct hr_rate_profile *p) {
    blk_wr32(row + HEVC_CFG_OFF_HRD38 + 0x00u, p->w38);
    blk_wr32(row + HEVC_CFG_OFF_HRD38 + 0x04u, p->w3c);
    blk_wr32(row + HEVC_CFG_OFF_HRD38 + 0x08u, p->w40);
    blk_wr32(row + HEVC_CFG_OFF_HRD38 + 0x0cu, p->w44);
    blk_wr32(row + HEVC_CFG_OFF_HRD38 + 0x10u, p->w48);
}

static int is_ff_photo_mode(uint32_t m) {
    return m == 0x01u || m == 0x03u || m == 0x08u || m == 0x0Au ||
           m == 0x12u || m == 0x55u || m == 0x66u || m == 0xA8u;
}

static int check_oril(int32_t fd) {
    const volatile uint32_t *h = (const volatile uint32_t *)(const volatile void *)hr_mmap_pa(fd, AVCAM_PA, 0);
    if (!h) return 0;
    int ok = (h[0] == ORIL_W0 && h[1] == ORIL_W1 && h[2] == ORIL_VER &&
              h[0xB8u / 4u] == ORIL_DATA_VA && h[0xBCu / 4u] == ORIL_DATA_SZ);
    hr_munmap_pa(h);
    return ok;
}

static int check_hevc_tables(int32_t fd) {
    uint32_t st0 = 0u, sz0 = 0u, ch_st = 0u;
    uint8_t ch_codec = 0u;
    if (read_u32_pa(fd, PA_HEVC_TBL0, &st0) < 0) return -1;
    if (read_u32_pa(fd, PA_HEVC_TBL0 + 4u, &sz0) < 0) return -1;
    if (read_u32_pa(fd, PA_HEVC_CH93, &ch_st) < 0) return -1;
    if (read_u8_pa(fd, PA_HEVC_CH93 + 0x1Eu, &ch_codec) < 0) return -1;
    return (st0 == 0x0Eu && sz0 == SZ_4K_U32 && ch_st == 0x0Eu && ch_codec == 0x02u) ? 1 : 0;
}

static int check_movie_pipe_active(int32_t fd) {
    const volatile uint8_t *m = hr_mmap_pa(fd, PA_MWRAP_W & PAGE_MASK_4K, 0);
    if (!m) return 1;
    uint32_t w = *(const volatile uint32_t *)(const volatile void *)(m + (PA_MWRAP_W & 0xFFFu));
    hr_munmap_pa(m);
    return !(w == 0u || w == MWRAP_W_PHOTO);
}

static void blk_copy(uint8_t *dst, const uint8_t *src, uint32_t n) {
    for (uint32_t i = 0u; i < n; i++) dst[i] = src[i];
}

static int validate_hevc_rtos_stock(const uint8_t *cfg, const uint8_t *ch93,
                                    const uint8_t *ch95) {
    for (uint32_t i = 0u; i < HEVC_CFG_ENTRY_CNT; i++) {
        const uint8_t *row = cfg + i * HEVC_CFG_ENTRY_SIZE;
        if (blk_rd32(row + 0x00u) != 0x0Eu ||
            blk_rd32(row + HEVC_CFG_OFF_ID) != (1u + i) ||
            row[HEVC_CFG_OFF_PROFILE] != HEVC_CFG_STOCK_PROFILE ||
            row[HEVC_CFG_OFF_CHROMA] != HEVC_CFG_STOCK_CHROMA ||
            row[HEVC_CFG_OFF_BITDEPTH] != HEVC_CFG_STOCK_BITDEPTH ||
            row[HEVC_CFG_OFF_EBC_LD] != HEVC_CFG_STOCK_EBC_LD ||
            row[HEVC_CFG_OFF_EBC_CD] != HEVC_CFG_STOCK_EBC_CD) {
            return 0;
        }
    }
    for (uint32_t i = 0u; i < HEVC_CH_ENTRY_CNT; i++) {
        const uint8_t *r93 = ch93 + i * HEVC_CH_ENTRY_SIZE;
        if (blk_rd32(r93 + 0x00u) != 0x0Eu ||
            blk_rd32(r93 + HEVC_CH_OFF_ID) != (1u + i) ||
            r93[HEVC_CH_OFF_CHROMA] != HEVC_CH_STOCK_CHROMA ||
            r93[HEVC_CH_OFF_BITDEPTH] != HEVC_CH_STOCK_BITDEPTH ||
            r93[HEVC_CH_OFF_CODEC_BYTE] != HEVC_CH_STOCK_CODEC ||
            r93[HEVC_CH_OFF_CODEC_BYTE + 1u] != HEVC_CH_STOCK_21 ||
            r93[HEVC_CH_OFF_EBC_LD] != HEVC_CH_STOCK_EBC_LD ||
            r93[HEVC_CH_OFF_EBC_CD] != HEVC_CH_STOCK_EBC_CD) {
            return 0;
        }
        const uint8_t *r95 = ch95 + i * HEVC_CH_ENTRY_SIZE;
        if (blk_rd32(r95 + 0x00u) != 0x0Eu ||
            blk_rd32(r95 + HEVC_CH_OFF_ID) != (3u + i) ||
            r95[HEVC_CH_OFF_CHROMA] != HEVC_CH_STOCK_CHROMA ||
            r95[HEVC_CH_OFF_BITDEPTH] != HEVC_CH_STOCK_BITDEPTH ||
            r95[HEVC_CH_OFF_CODEC_BYTE] != HEVC_CH_STOCK_CODEC ||
            r95[HEVC_CH_OFF_CODEC_BYTE + 1u] != HEVC_CH_STOCK_21 ||
            r95[HEVC_CH_OFF_EBC_LD] != HEVC_CH_STOCK_EBC_LD ||
            r95[HEVC_CH_OFF_EBC_CD] != HEVC_CH_STOCK_EBC_CD) {
            return 0;
        }
    }
    return 1;
}

static int hr_bytes_eq(const uint8_t *a, const uint8_t *b, uint32_t n) {
    for (uint32_t i = 0u; i < n; i++) {
        if (a[i] != b[i]) return 0;
    }
    return 1;
}

static int hr_preflight_stream_stub(int32_t fd) {
    uint8_t buf[STREAM_STUB_LEN];
    if (read_pa_block(fd, PA_STREAM_STUB, buf, STREAM_STUB_LEN) < 0) return 0;
    return hr_bytes_eq(buf, HR_STUB_STOCK, STREAM_STUB_LEN) ||
           hr_bytes_eq(buf, HR_STUB_PATCH0, STREAM_STUB_LEN) ||
           hr_bytes_eq(buf, HR_STUB_PATCH1, STREAM_STUB_LEN) ||
           hr_bytes_eq(buf, HR_STUB_PATCH2, STREAM_STUB_LEN);
}

static uint32_t hr_hd_rate_idx(uint32_t cfg_hd_rate) {
    return (cfg_hd_rate <= HR_HD_RATE_100M) ? cfg_hd_rate : HR_HD_RATE_50M_STOCK;
}

static const uint8_t *hr_select_stream_stub(uint32_t cfg_target) {
    if (cfg_target == HR_TARGET_4K_ONLY) return HR_STUB_PATCH2;
    if (cfg_target == HR_TARGET_HD_ONLY) return HR_STUB_PATCH1;
    return HR_STUB_PATCH0;
}

static int hr_set_rtos_hevc(volatile struct hr_state *st, int want_on) {
    uint32_t had_patch = __atomic_load_n(&st->rtos_patched, __ATOMIC_ACQUIRE);
    uint32_t had_saved = st->rtos_tables_saved;
    if (!want_on && !had_patch && !had_saved) {
        st->rtos_rc = 0;
        return 0;
    }

    int32_t fd = hr_open_devmem();
    if (is_err(fd)) {
        st->rtos_rc = -1;
        return -1;
    }

    int rc = 0;
    uint32_t mv = 0u;
    uint8_t cfg_work[HEVC_CFG_TOTAL_SIZE];
    uint8_t ch93_work[HEVC_CH_TOTAL_SIZE];
    uint8_t ch_work[HEVC_CH_TOTAL_SIZE];

    if (!check_oril(fd)) { rc = -2; goto out; }
    if (read_u32_pa(fd, PA_MODE, &mv) < 0) { rc = -3; goto out; }
    if (want_on) {
        if (!is_ff_photo_mode(mv)) { rc = -11; goto out; }
        uint32_t lp = 0u;
        if (read_u32_pa(fd, PA_OG_LP726, &lp) < 0) { rc = -3; goto out; }
        if (lp != OG_LP726_STOCK) { rc = -14; goto out; }
        int hok = check_hevc_tables(fd);
        if (hok < 0) { rc = -3; goto out; }
        if (hok == 0) { rc = -16; goto out; }
    }

    if (check_movie_pipe_active(fd)) { rc = -13; goto out; }

    {
        uint16_t cur = 0u, br = 0u;
        if (read_u16_pa(fd, PA_STREAM_MOV, &cur) < 0 ||
            read_u16_pa(fd, PA_STREAM_BR, &br) < 0) { rc = -3; goto out; }
        if (br != INSN_BR_ANCHOR || (cur != INSN_ST_AVC && cur != INSN_ST_HEVC_BR)) {
            rc = -9;
            goto out;
        }
        if (!hr_preflight_stream_stub(fd)) {
            rc = -9;
            goto out;
        }
    }

    if (want_on) {
        if (!st->rtos_tables_saved) {
            if (read_pa_block(fd, PA_HEVC_CFG, (uint8_t *)st->rtos_cfg_bak, HEVC_CFG_TOTAL_SIZE) < 0 ||
                read_pa_block(fd, PA_HEVC_CH93, (uint8_t *)st->rtos_ch93_bak, HEVC_CH_TOTAL_SIZE) < 0 ||
                read_pa_block(fd, PA_HEVC_CH95, (uint8_t *)st->rtos_ch_bak, HEVC_CH_TOTAL_SIZE) < 0) {
                rc = -17;
                goto out;
            }
            if (!validate_hevc_rtos_stock((const uint8_t *)st->rtos_cfg_bak,
                                          (const uint8_t *)st->rtos_ch93_bak,
                                          (const uint8_t *)st->rtos_ch_bak)) {
                rc = -18;
                goto out;
            }
            st->rtos_tables_saved = 1u;
        }

        blk_copy(cfg_work, (const uint8_t *)st->rtos_cfg_bak, HEVC_CFG_TOTAL_SIZE);
        blk_copy(ch93_work, (const uint8_t *)st->rtos_ch93_bak, HEVC_CH_TOTAL_SIZE);
        blk_copy(ch_work, (const uint8_t *)st->rtos_ch_bak, HEVC_CH_TOTAL_SIZE);
        uint32_t recq = hr_eff_recq(st);
        uint32_t idx = hr_sel_prof_idx((uint32_t)st->cfg_bitrate, recq);
        uint32_t hd_idx = hr_hd_rate_idx((uint32_t)st->cfg_hd_rate);
        const struct hr_rate_profile *prof4k = &HR_PROFILES[idx];
        const struct hr_rate_profile *profhd = &HR_HD_PROFILES[hd_idx];
        uint32_t pq4k = (recq == HEVC_LPCM_RECQ_100M) ? HEVC_PQ_100M : HEVC_PQ_60M;
        for (uint32_t i = 0u; i < HEVC_CFG_ENTRY_CNT; i++) {
            uint8_t *row = cfg_work + i * HEVC_CFG_ENTRY_SIZE;
            if (i < 2u) {
                blk_wr32(row + HEVC_CFG_OFF_PQ, pq4k);
                hr_apply_hrd_to_cfg_row(row, prof4k);
            } else {
                blk_wr32(row + HEVC_CFG_OFF_PQ, HEVC_PQ_HD);
                hr_apply_hrd_to_cfg_row(row, profhd);
            }
        }
        for (uint32_t i = 0u; i < HEVC_CH_ENTRY_CNT; i++) {
            uint8_t *r93 = ch93_work + i * HEVC_CH_ENTRY_SIZE;
            uint8_t *r95 = ch_work + i * HEVC_CH_ENTRY_SIZE;
            blk_wr32(r93 + HEVC_CH_OFF_PQ, pq4k);
            blk_wr32(r95 + HEVC_CH_OFF_PQ, HEVC_PQ_HD);
        }

        const uint8_t *stub = hr_select_stream_stub((uint32_t)st->cfg_target);
        rc = write_pa_block_verified(fd, PA_HEVC_CFG, cfg_work, HEVC_CFG_TOTAL_SIZE);
        if (rc == 0) {
            rc = write_pa_block_verified(fd, PA_HEVC_CH93, ch93_work, HEVC_CH_TOTAL_SIZE);
        }
        if (rc == 0) {
            rc = write_pa_block_verified(fd, PA_HEVC_CH95, ch_work, HEVC_CH_TOTAL_SIZE);
        }
        if (rc == 0) {
            rc = write_pa_block_verified(fd, PA_STREAM_STUB, stub, STREAM_STUB_LEN);
        }
        if (rc == 0) {
            rc = write_u16_pa_verified(fd, PA_STREAM_MOV, INSN_ST_HEVC_BR, INSN_ST_AVC);
        }
        if (rc != 0) {
            (void)write_u16_pa_verified(fd, PA_STREAM_MOV, INSN_ST_AVC, INSN_ST_HEVC_BR);
            (void)write_pa_block_verified(fd, PA_STREAM_STUB, HR_STUB_STOCK, STREAM_STUB_LEN);
            (void)write_pa_block_verified(fd, PA_HEVC_CFG, (const uint8_t *)st->rtos_cfg_bak, HEVC_CFG_TOTAL_SIZE);
            (void)write_pa_block_verified(fd, PA_HEVC_CH93, (const uint8_t *)st->rtos_ch93_bak, HEVC_CH_TOTAL_SIZE);
            (void)write_pa_block_verified(fd, PA_HEVC_CH95, (const uint8_t *)st->rtos_ch_bak, HEVC_CH_TOTAL_SIZE);
            st->rtos_tables_saved = 0u;
            __atomic_store_n(&st->rtos_patched, 0u, __ATOMIC_RELEASE);
        } else {
            __atomic_store_n(&st->rtos_patched, 1u, __ATOMIC_RELEASE);
        }
    } else {
        /* Restore branch FIRST before restoring stub bytes and tables */
        rc = write_u16_pa_verified(fd, PA_STREAM_MOV, INSN_ST_AVC, INSN_ST_HEVC_BR);
        if (rc == 0) {
            rc = write_pa_block_verified(fd, PA_STREAM_STUB, HR_STUB_STOCK, STREAM_STUB_LEN);
        }
        if (rc == 0) {
            if (st->rtos_tables_saved) {
                int r1 = write_pa_block_verified(fd, PA_HEVC_CFG, (const uint8_t *)st->rtos_cfg_bak, HEVC_CFG_TOTAL_SIZE);
                int r2 = write_pa_block_verified(fd, PA_HEVC_CH93, (const uint8_t *)st->rtos_ch93_bak, HEVC_CH_TOTAL_SIZE);
                int r3 = write_pa_block_verified(fd, PA_HEVC_CH95, (const uint8_t *)st->rtos_ch_bak, HEVC_CH_TOTAL_SIZE);
                if (r1 == 0 && r2 == 0 && r3 == 0) {
                    st->rtos_tables_saved = 0u;
                    __atomic_store_n(&st->rtos_patched, 0u, __ATOMIC_RELEASE);
                } else {
                    rc = (r1 != 0) ? r1 : ((r2 != 0) ? r2 : r3);
                    (void)write_pa_block_verified(fd, PA_STREAM_STUB, hr_select_stream_stub((uint32_t)st->cfg_target), STREAM_STUB_LEN);
                    (void)write_u16_pa_verified(fd, PA_STREAM_MOV, INSN_ST_HEVC_BR, INSN_ST_AVC);
                }
            } else {
                __atomic_store_n(&st->rtos_patched, 0u, __ATOMIC_RELEASE);
            }
        }
    }

out:
    hr_close(fd);
    st->rtos_rc = rc;

    struct hr_lbuf lb;
    lb.n = 0u;
    lb_str(&lb, "RTOS w="); lb_hex8(&lb, (uint32_t)want_on);
    lb_str(&lb, " rc="); lb_hex32(&lb, (uint32_t)rc);
    lb_str(&lb, " mv="); lb_hex8(&lb, mv);
    lb_str(&lb, " act="); lb_hex8(&lb, st->rtos_patched);
    lb_str(&lb, " t="); lb_hex8(&lb, st->cfg_target);
    lb_str(&lb, " hd="); lb_hex8(&lb, st->cfg_hd_rate);
    hr_osd_set_line2(st, lb.b, lb.n);
    lb_flush(&lb);
    return rc;
}

static uint32_t hr_lpcmhd_entry_off(uint32_t idx) {
    if (idx == 0u) return OFF_MPR_LPCM_HD0;
    if (idx == 1u) return OFF_MPR_LPCM_HD1;
    if (idx == 2u) return OFF_MPR_LPCM_HD2;
    return OFF_MPR_LPCM_HD3;
}

static int hr_check_lpcmhd_entry(const volatile uint8_t *e) {
    return *(const volatile uint32_t *)(e + LPCMHD_OFF_CODEC)  == HEVC_LPCM_STOCK_CODEC &&
           *(const volatile uint32_t *)(e + LPCMHD_OFF_R1)     == LPCMHD_STOCK_R1 &&
           *(const volatile uint32_t *)(e + LPCMHD_OFF_RECQ)   == LPCMHD_STOCK_RECQ_AVC &&
           *(const volatile uint32_t *)(e + LPCMHD_OFF_AUTYPE) == LPCMHD_STOCK_AUTYPE &&
           *(const volatile uint32_t *)(e + LPCMHD_OFF_R2)     == LPCMHD_STOCK_R2 &&
           *(const volatile uint32_t *)(e + LPCMHD_OFF_4CC)    == HEVC_LPCM_STOCK_4CC &&
           *(const volatile uint32_t *)(e + LPCMHD_OFF_SIZE)   == LPCMHD_STOCK_SIZE &&
           *(const volatile uint32_t *)(e + LPCMHD_OFF_MP4A)   == LPCMHD_STOCK_MP4A;
}

/* Pure-RAM RW .data patch for all 6 4K AVI_CONF_PROF_DEF_SET_MP4_XAVC_HEVC_LPCM entries
 * and 4 1080p60/50 LPCM hvc1 entries (tbl[16]). Validates stock entries on first activation,
 * supports live repeated updates while enabled, and restores exact stock on disable. */
static int hr_patch_hevc_lpcm_60m(int enable) {
    volatile struct hr_state *st = ST;
    if (!st->mpr_base || !st->mpr_rw_lo || !st->mpr_rw_hi) {
        return enable ? -1 : 0;
    }
    uintptr_t start = st->mpr_base + OFF_MPR_HEVC_LPCM_PROF;
    uintptr_t end = start + (uintptr_t)HEVC_LPCM_ENTRY_CNT * HEVC_LPCM_ENTRY_STRIDE;
    if (start < st->mpr_rw_lo || end > st->mpr_rw_hi) {
        return enable ? -2 : 0;
    }

    if (enable) {
        int first = (__atomic_load_n(&st->lpcm_prof_valid, __ATOMIC_ACQUIRE) == 0u) ||
                    (__atomic_load_n(&st->av_prof_patched, __ATOMIC_ACQUIRE) == 0u);
        for (uint32_t i = 0u; i < HEVC_LPCM_ENTRY_CNT; i++) {
            volatile uint8_t *e = (volatile uint8_t *)(start + (uintptr_t)i * HEVC_LPCM_ENTRY_STRIDE);
            if (*(volatile uint32_t *)(e + HEVC_LPCM_OFF_CODEC) != HEVC_LPCM_STOCK_CODEC ||
                *(volatile uint32_t *)(e + HEVC_LPCM_OFF_4CC)   != HEVC_LPCM_STOCK_4CC ||
                *(volatile uint32_t *)(e + HEVC_LPCM_OFF_SIZE)  != HEVC_LPCM_STOCK_SIZE) {
                return -3;
            }
            if (first &&
                (*(volatile uint32_t *)(e + HEVC_LPCM_OFF_RECQ) != HEVC_LPCM_STOCK_RECQ ||
                 *(volatile uint32_t *)(e + HEVC_LPCM_OFF_AVG)  != HEVC_LPCM_STOCK_AVG ||
                 *(volatile uint32_t *)(e + HEVC_LPCM_OFF_MAX)  != HEVC_LPCM_STOCK_MAX)) {
                return -3;
            }
        }
        int hd_in_bounds = 1;
        for (uint32_t j = 0u; j < LPCMHD_ENTRY_CNT; j++) {
            uintptr_t hs = st->mpr_base + hr_lpcmhd_entry_off(j);
            if (hs < st->mpr_rw_lo || hs + HEVC_LPCM_ENTRY_STRIDE > st->mpr_rw_hi) {
                hd_in_bounds = 0;
                break;
            }
        }
        if (hd_in_bounds && !st->lpcmhd_bak_valid) {
            for (uint32_t j = 0u; j < LPCMHD_ENTRY_CNT; j++) {
                const volatile uint8_t *e = (const volatile uint8_t *)(st->mpr_base + hr_lpcmhd_entry_off(j));
                if (!hr_check_lpcmhd_entry(e)) return -4;
                volatile uint8_t *b = st->lpcmhd_bak + j * HEVC_LPCM_ENTRY_STRIDE;
                for (uint32_t i = 0u; i < HEVC_LPCM_ENTRY_STRIDE; i++) b[i] = e[i];
            }
            st->lpcmhd_bak_valid = 1u;
        }
        uint32_t recq = hr_eff_recq(st);
        uint32_t idx = hr_sel_prof_idx((uint32_t)st->cfg_bitrate, recq);
        uint32_t avg = HR_PROFILES[idx].avg_kbps;
        uint32_t max = HR_PROFILES[idx].max_kbps;
        for (uint32_t i = 0u; i < HEVC_LPCM_ENTRY_CNT; i++) {
            volatile uint8_t *e = (volatile uint8_t *)(start + (uintptr_t)i * HEVC_LPCM_ENTRY_STRIDE);
            *(volatile uint32_t *)(e + HEVC_LPCM_OFF_RECQ) = recq;
            *(volatile uint32_t *)(e + HEVC_LPCM_OFF_AVG)  = avg;
            *(volatile uint32_t *)(e + HEVC_LPCM_OFF_MAX)  = max;
        }
        if (hd_in_bounds && st->lpcmhd_bak_valid) {
            uint32_t hd_idx = hr_hd_rate_idx((uint32_t)st->cfg_hd_rate);
            uint32_t hd_avg = HR_HD_PROFILES[hd_idx].avg_kbps;
            uint32_t hd_max = HR_HD_PROFILES[hd_idx].max_kbps;
            for (uint32_t j = 0u; j < LPCMHD_ENTRY_CNT; j++) {
                volatile uint8_t *e = (volatile uint8_t *)(st->mpr_base + hr_lpcmhd_entry_off(j));
                *(volatile uint32_t *)(e + LPCMHD_OFF_RECQ)   = LPCMHD_PATCH_RECQ;
                *(volatile uint32_t *)(e + LPCMHD_OFF_AUTYPE) = LPCMHD_PATCH_AUTYPE;
                *(volatile uint32_t *)(e + HEVC_LPCM_OFF_AVG) = hd_avg;
                *(volatile uint32_t *)(e + HEVC_LPCM_OFF_MAX) = hd_max;
                for (uint32_t i = 0u; i < LPCMHD_APRF_LEN; i++) {
                    e[LPCMHD_OFF_APRF + i] = HR_LPCM_APRF[i];
                }
            }
        }
        dsb_sy();
        __atomic_store_n(&st->lpcm_prof_valid, 1u, __ATOMIC_RELEASE);
        __atomic_store_n(&st->av_prof_patched, 1u, __ATOMIC_RELEASE);
        return 0;
    }

    if (__atomic_load_n(&st->av_prof_patched, __ATOMIC_ACQUIRE) == 0u &&
        __atomic_load_n(&st->lpcm_prof_valid, __ATOMIC_ACQUIRE) == 0u &&
        !st->lpcmhd_bak_valid) {
        return 0;
    }
    for (uint32_t i = 0u; i < HEVC_LPCM_ENTRY_CNT; i++) {
        volatile uint8_t *e = (volatile uint8_t *)(start + (uintptr_t)i * HEVC_LPCM_ENTRY_STRIDE);
        *(volatile uint32_t *)(e + HEVC_LPCM_OFF_RECQ) = HEVC_LPCM_STOCK_RECQ;
        *(volatile uint32_t *)(e + HEVC_LPCM_OFF_AVG)  = HEVC_LPCM_STOCK_AVG;
        *(volatile uint32_t *)(e + HEVC_LPCM_OFF_MAX)  = HEVC_LPCM_STOCK_MAX;
    }
    if (st->lpcmhd_bak_valid) {
        for (uint32_t j = 0u; j < LPCMHD_ENTRY_CNT; j++) {
            volatile uint8_t *e = (volatile uint8_t *)(st->mpr_base + hr_lpcmhd_entry_off(j));
            const volatile uint8_t *b = st->lpcmhd_bak + j * HEVC_LPCM_ENTRY_STRIDE;
            for (uint32_t i = 0u; i < HEVC_LPCM_ENTRY_STRIDE; i++) e[i] = b[i];
        }
        st->lpcmhd_bak_valid = 0u;
    }
    dsb_sy();
    __atomic_store_n(&st->lpcm_prof_valid, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&st->av_prof_patched, 0u, __ATOMIC_RELEASE);
    return 0;
}

static void hr_sync_patches(volatile struct hr_state *st) {
    uint32_t en = __atomic_load_n(&st->enabled, __ATOMIC_ACQUIRE);
    uint32_t mode = (uint32_t)__atomic_load_n(&st->cfg_mode, __ATOMIC_ACQUIRE);
    int want_rtos   = (en != 0u) && (mode == HR_MODE_HYBRID || mode == HR_MODE_HYBRID_PREREC);
    int want_rodata = (en != 0u) && (mode == HR_MODE_MUX_ONLY || mode == HR_MODE_HYBRID || mode == HR_MODE_HYBRID_PREREC);

    /* v0.20 fail-closed ordering: patch/verify RTOS first, and only apply libmpr format
     * patches if RTOS is actually active for Hybrid modes. Prevents half-patched state
     * when Hybrid was enabled outside Photo mode (RTOS precondition failed). */
    int rtos_rc = 0;
    if (want_rtos) {
        uint32_t was_patched = __atomic_load_n(&st->rtos_patched, __ATOMIC_ACQUIRE);
        rtos_rc = hr_set_rtos_hevc(st, 1);
        if (rtos_rc == -13 && was_patched != 0u) {
            __atomic_store_n(&st->rtos_dirty, 1u, __ATOMIC_RELEASE);
        }
    } else {
        (void)hr_set_rtos_hevc(st, 0);
    }
    int rtos_active = (__atomic_load_n(&st->rtos_patched, __ATOMIC_ACQUIRE) != 0u);
    int apply_ro = want_rodata && (!want_rtos || rtos_active);
    (void)hr_set_rodata_fmt(st, apply_ro);
    (void)hr_patch_hevc_lpcm_60m(apply_ro ? 1 : 0);
    if (want_rtos && rtos_active && rtos_rc == 0) {
        __atomic_store_n(&st->rtos_dirty, 0u, __ATOMIC_RELEASE);
    }
    hr_osd_set_status_line1(st);
}

/* Apply deferred RTOS HRD table update (requested by SetRecQuality) at a safe
 * pre-recording boundary instead of inside SetRecQuality itself. */
static void hr_flush_rtos_dirty(volatile struct hr_state *st) {
    if (__atomic_load_n(&st->rtos_dirty, __ATOMIC_ACQUIRE) == 0u) return;
    uint32_t en = __atomic_load_n(&st->enabled, __ATOMIC_ACQUIRE);
    uint32_t mode = (uint32_t)__atomic_load_n(&st->cfg_mode, __ATOMIC_ACQUIRE);
    if (!(en != 0u && (mode == HR_MODE_HYBRID || mode == HR_MODE_HYBRID_PREREC) &&
          __atomic_load_n(&st->rtos_patched, __ATOMIC_ACQUIRE) != 0u)) {
        __atomic_store_n(&st->rtos_dirty, 0u, __ATOMIC_RELEASE);
        return;
    }
    int rrc = hr_set_rtos_hevc(st, 1);
    if (rrc != -13) {
        __atomic_store_n(&st->rtos_dirty, 0u, __ATOMIC_RELEASE);
    }
}

static int32_t hr_setrecq_hook(void *self, void *param, uint32_t count) {
    volatile struct hr_state *st = ST;
    fn_set_recq_t orig = st->prev_obj_setrecq;
    /* v0.20: recursion guard + call original BEFORE touching tables; no /dev/mem,
     * mprotect, or UI widget calls inside SetRecQuality. */
    if (__atomic_exchange_n(&st->setrecq_busy, 1u, __ATOMIC_ACQ_REL) != 0u) {
        return (orig && orig != &hr_setrecq_hook) ? orig(self, param, count) : -1;
    }
    (void)__atomic_add_fetch(&st->in_hook, 1u, __ATOMIC_ACQ_REL);

    int32_t rc = (orig && orig != &hr_setrecq_hook) ? orig(self, param, count) : -1;

    uint32_t recq = 0u;
    uint32_t any_recq = 0u;
    if (param != (void *)0 && count >= 1u && count <= 16u) {
        const uint8_t *base = (const uint8_t *)param;
        for (uint32_t i = 0u; i < count; i++) {
            uint32_t v = *(const volatile uint32_t *)(const void *)(base + i * 8u + 4u);
            if (v >= 1u && v <= 0x29u) {
                any_recq = v;
                if (v == HEVC_LPCM_RECQ_60M || v == HEVC_LPCM_RECQ_100M) {
                    recq = v;
                    break;
                }
            }
        }
    }
    if (any_recq != 0u) {
        __atomic_store_n(&st->cur_recq, any_recq, __ATOMIC_RELEASE);
    }

    uint32_t en = __atomic_load_n(&st->enabled, __ATOMIC_ACQUIRE);
    if (recq != 0u) {
        __atomic_store_n(&st->last_recq, (int32_t)recq, __ATOMIC_RELEASE);
        if (en != 0u) {
            uint32_t mode = (uint32_t)__atomic_load_n(&st->cfg_mode, __ATOMIC_ACQUIRE);
            if (mode == HR_MODE_MUX_ONLY || mode == HR_MODE_HYBRID || mode == HR_MODE_HYBRID_PREREC) {
                (void)hr_patch_hevc_lpcm_60m(1);
            }
            if ((mode == HR_MODE_HYBRID || mode == HR_MODE_HYBRID_PREREC) &&
                __atomic_load_n(&st->rtos_patched, __ATOMIC_ACQUIRE) != 0u) {
                __atomic_store_n(&st->rtos_dirty, 1u, __ATOMIC_RELEASE);
            }
            hr_osd_set_status_line1(st);
        }
    }

    if (en != 0u) {
        struct hr_lbuf lb;
        lb.n = 0u;
        lb_str(&lb, "RECQ q="); lb_hex32(&lb, recq);
        lb_str(&lb, " rc="); lb_hex32(&lb, (uint32_t)rc);
        lb_str(&lb, " rtq="); lb_hex8(&lb, st->rtos_dirty);
        lb_flush(&lb);
    }

    (void)__atomic_sub_fetch(&st->in_hook, 1u, __ATOMIC_ACQ_REL);
    __atomic_store_n(&st->setrecq_busy, 0u, __ATOMIC_RELEASE);
    return rc;
}

static void hr_quiesce(volatile struct hr_state *st) {
    uint32_t t0 = hr_now_ms();
    while (__atomic_load_n(&st->in_hook, __ATOMIC_ACQUIRE) != 0u) {
        if ((uint32_t)(hr_now_ms() - t0) >= HR_QUIESCE_MAX_MS) {
            break;
        }
        hr_yield();
    }
}

static int32_t hr_pre_rec_hook(void *self, void *param) {
    volatile struct hr_state *st = ST;
    (void)__atomic_add_fetch(&st->in_hook, 1u, __ATOMIC_ACQ_REL);
    fn_pre_rec_t orig = st->prev_pre;
    hr_flush_rtos_dirty(st);
    uint32_t mode = (uint32_t)__atomic_load_n(&st->cfg_mode, __ATOMIC_ACQUIRE);
    uint32_t en = __atomic_load_n(&st->enabled, __ATOMIC_ACQUIRE);
    uint32_t ro = __atomic_load_n(&st->rodata_patched, __ATOMIC_ACQUIRE);
    uint32_t rt = __atomic_load_n(&st->rtos_patched, __ATOMIC_ACQUIRE);
    uint32_t curq = __atomic_load_n(&st->cur_recq, __ATOMIC_ACQUIRE);
    int recq_ok = (curq == 0u || curq == HEVC_LPCM_RECQ_60M || curq == HEVC_LPCM_RECQ_100M);
    int do_patch = (en != 0u) && (mode == HR_MODE_HYBRID_PREREC) && (ro != 0u) && (rt != 0u) && recq_ok;
    int patched = 0;

    if (en && param != (void *)0) {
        uint8_t *p = (uint8_t *)param;
        uint32_t ct = *(volatile uint32_t *)(void *)(p + PREREC_OFF_CONTENT);
        uint32_t vc = *(volatile uint32_t *)(void *)(p + PREREC_OFF_VCODEC);
        if (do_patch && ct == MPR_CONTENT_XAVCS && vc == MPR_VCODEC_AVC) {
            *(volatile uint32_t *)(void *)(p + PREREC_OFF_VCODEC) = MPR_VCODEC_HEVC;
            patched = 1;
        }
        struct hr_lbuf lb;
        lb.n = 0u;
        lb_str(&lb, "PRE m="); lb_hex8(&lb, mode);
        lb_str(&lb, " ro="); lb_hex8(&lb, ro);
        lb_str(&lb, " rt="); lb_hex8(&lb, rt);
        lb_str(&lb, " pat="); lb_hex8(&lb, (uint32_t)patched);
        hr_osd_set_line2(st, lb.b, lb.n);
        lb_flush(&lb);
    }

    int32_t rc = orig ? orig(self, param) : -1;

    if (patched) {
        uint8_t *p = (uint8_t *)param;
        *(volatile uint32_t *)(void *)(p + PREREC_OFF_VCODEC) = MPR_VCODEC_AVC;
    }
    if (en) {
        (void)__atomic_add_fetch(&st->pre_hits, 1u, __ATOMIC_RELAXED);
        struct hr_lbuf lb;
        lb.n = 0u;
        lb_str(&lb, "PRE_OUT rc="); lb_hex32(&lb, (uint32_t)rc);
        hr_osd_set_line2(st, lb.b, lb.n);
        lb_flush(&lb);
    }

    (void)__atomic_sub_fetch(&st->in_hook, 1u, __ATOMIC_ACQ_REL);
    return rc;
}

static int hr_read_feacore_line(void *mpr_self, uint32_t line,
                                uint32_t *out_vq, uint32_t *out_res,
                                uint32_t *out_fr, uint32_t *out_scan) {
    if (line >= ENTERREC_MAX_COUNT) return 0;
    uintptr_t p_self = (uintptr_t)mpr_self;
    if (p_self < 0x10000u || (p_self & 3u) != 0u) return 0;
    uintptr_t p_fea_if = *(const volatile uintptr_t *)(const void *)p_self;
    if (p_fea_if < 0x10000u || (p_fea_if & 3u) != 0u) return 0;
    uintptr_t p_fea_core = *(const volatile uintptr_t *)(const void *)(p_fea_if + FEAIF_OFF_FEACORE);
    if (p_fea_core < 0x10000u || (p_fea_core & 3u) != 0u) return 0;

    uintptr_t slot = p_fea_core + line * FEACORE_LINE_STRIDE;
    uint32_t vq   = *(const volatile uint32_t *)(const void *)(slot + FEACORE_OFF_VQUALITY);
    uint32_t res  = *(const volatile uint32_t *)(const void *)(slot + FEACORE_OFF_VRESOLUTION);
    uint32_t fr   = *(const volatile uint32_t *)(const void *)(slot + FEACORE_OFF_FRAMERATE);
    uint32_t scan = *(const volatile uint32_t *)(const void *)(slot + FEACORE_OFF_SCANMODE);
    if (vq > MPR_VQUAL_MAX || res > MPR_VRES_MAX || fr > MPR_FR_MAX || scan > MPR_SCAN_MAX) return 0;
    *out_vq   = vq;
    *out_res  = res;
    *out_fr   = fr;
    *out_scan = scan;
    return 1;
}

static int32_t hr_enter_rec_hook(void *self, void *param, uint32_t count, uint32_t flags) {
    volatile struct hr_state *st = ST;
    (void)__atomic_add_fetch(&st->in_hook, 1u, __ATOMIC_ACQ_REL);
    fn_enter_rec_t orig = st->prev_ent;
    hr_flush_rtos_dirty(st);
    uint32_t mode = (uint32_t)__atomic_load_n(&st->cfg_mode, __ATOMIC_ACQUIRE);
    uint32_t en = __atomic_load_n(&st->enabled, __ATOMIC_ACQUIRE);
    uint32_t ro = __atomic_load_n(&st->rodata_patched, __ATOMIC_ACQUIRE);
    uint32_t rt = __atomic_load_n(&st->rtos_patched, __ATOMIC_ACQUIRE);
    uint32_t target = (uint32_t)__atomic_load_n(&st->cfg_target, __ATOMIC_ACQUIRE);
    int allow4k = (target != HR_TARGET_HD_ONLY);
    int allowhd = (target != HR_TARGET_4K_ONLY);

    int do_patch = 0;
    if (en != 0u && ro != 0u) {
        if (mode == HR_MODE_MUX_ONLY) {
            do_patch = 1;
        } else if ((mode == HR_MODE_HYBRID || mode == HR_MODE_HYBRID_PREREC) && rt != 0u) {
            do_patch = 1;
        }
    }

    uint32_t patched_mask = 0u;
    if (en && param != (void *)0 && count >= 1u && count <= ENTERREC_MAX_COUNT) {
        for (uint32_t i = 0u; i < count; i++) {
            uint8_t *e = (uint8_t *)param + i * ENTERREC_STRIDE;
            uint32_t line = *(volatile uint32_t *)(void *)(e + ENTERREC_OFF_LINE);
            uint32_t ct   = *(volatile uint32_t *)(void *)(e + ENTERREC_OFF_CONTENT);
            uint32_t vc   = *(volatile uint32_t *)(void *)(e + ENTERREC_OFF_VCODEC);
            uint32_t vq   = *(volatile uint32_t *)(void *)(e + ENTERREC_OFF_VQUALITY);
            uint32_t epfr = *(volatile uint32_t *)(void *)(e + ENTERREC_OFF_FRAMERATE);
            uint32_t epsc = *(volatile uint32_t *)(void *)(e + ENTERREC_OFF_SCANMODE);
            if (!do_patch || ct != MPR_CONTENT_XAVCS || vc != MPR_VCODEC_AVC) continue;

            int is_4k = 0, is_hd = 0;
            int ep_is_hd_60_50 = ((epfr == MPR_FR_50P || epfr == MPR_FR_59_94P) && epsc != 0u);
            uint32_t live_vq = 0u, live_res = 0u, live_fr = 0u, live_scan = 0u;
            if (hr_read_feacore_line(self, line, &live_vq, &live_res, &live_fr, &live_scan)) {
                if ((live_res == MPR_VRES_4K_UHD || live_res == MPR_VRES_4K_DCI) &&
                    (live_vq == HEVC_LPCM_RECQ_60M || live_vq == HEVC_LPCM_RECQ_100M)) {
                    __atomic_store_n(&st->cur_recq, live_vq, __ATOMIC_RELEASE);
                    if (allow4k) is_4k = 1;
                } else if (ep_is_hd_60_50) {
                    /* Cold-boot safe: EnterRec may run before SetRecQuality, when FeaCore
                     * still holds defaults (res=1, vq=1). Block 25M (vq=0x19) / other VQs. */
                    int hd_vq_ok = (live_res == MPR_VRES_1080P && live_vq == HEVC_LPCM_RECQ_HD_50M) ||
                                   (live_res == 1u && live_vq == 1u);
                    if (hd_vq_ok) {
                        __atomic_store_n(&st->cur_recq, HEVC_LPCM_RECQ_HD_50M, __ATOMIC_RELEASE);
                        if (allowhd) is_hd = 1;
                    }
                }
            } else {
                /* Fallback when FeaCore chain is unavailable */
                if (ep_is_hd_60_50) {
                    if (allowhd && (vq == 0u || vq == HEVC_LPCM_RECQ_HD_50M)) is_hd = 1;
                } else if (allow4k && (vq == 0u || vq == HEVC_LPCM_RECQ_60M || vq == HEVC_LPCM_RECQ_100M)) {
                    is_4k = 1;
                }
            }
            if (is_4k || is_hd) {
                *(volatile uint32_t *)(void *)(e + ENTERREC_OFF_VCODEC) = MPR_VCODEC_HEVC;
                patched_mask |= (1u << i);
            }
        }

        struct hr_lbuf lb;
        lb.n = 0u;
        lb_str(&lb, "ENT m="); lb_hex8(&lb, mode);
        lb_str(&lb, " t="); lb_hex8(&lb, target);
        lb_str(&lb, " cnt="); lb_hex8(&lb, count);
        lb_str(&lb, " pat="); lb_hex8(&lb, patched_mask);
        hr_osd_set_line2(st, lb.b, lb.n);
        lb_flush(&lb);
    }

    int32_t rc = orig ? orig(self, param, count, flags) : -1;

    if (patched_mask != 0u) {
        for (uint32_t i = 0u; i < count; i++) {
            if (patched_mask & (1u << i)) {
                uint8_t *e = (uint8_t *)param + i * ENTERREC_STRIDE;
                *(volatile uint32_t *)(void *)(e + ENTERREC_OFF_VCODEC) = MPR_VCODEC_AVC;
            }
        }
    }
    if (en) {
        (void)__atomic_add_fetch(&st->ent_hits, 1u, __ATOMIC_RELAXED);
        uint32_t cb05 = 0u, cb0f = 0u;
        if (st->mpr_rw_lo && st->mpr_base + LIBMPR_BSS_CB05_OFF + 4u <= st->mpr_rw_hi) {
            cb05 = *(const volatile uint32_t *)(st->mpr_base + LIBMPR_BSS_CB05_OFF);
            cb0f = *(const volatile uint32_t *)(st->mpr_base + LIBMPR_BSS_CB0F_OFF);
        }
        struct hr_lbuf lb;
        lb.n = 0u;
        lb_str(&lb, "ENT_OUT rc="); lb_hex32(&lb, (uint32_t)rc);
        lb_str(&lb, " c5="); lb_hex32(&lb, cb05);
        lb_str(&lb, " cf="); lb_hex32(&lb, cb0f);
        hr_osd_set_line2(st, lb.b, lb.n);
        lb_flush(&lb);
    }

    (void)__atomic_sub_fetch(&st->in_hook, 1u, __ATOMIC_ACQ_REL);
    return rc;
}

static int32_t hr_rec_start_hook(void *self, void *param, uint32_t count) {
    volatile struct hr_state *st = ST;
    (void)__atomic_add_fetch(&st->in_hook, 1u, __ATOMIC_ACQ_REL);
    fn_rec_start_t orig = st->prev_rs;
    uint32_t en = __atomic_load_n(&st->enabled, __ATOMIC_ACQUIRE);

    if (en) {
        struct hr_lbuf lb;
        lb.n = 0u;
        lb_str(&lb, "RS_IN cnt="); lb_hex8(&lb, count);
        hr_osd_set_line2(st, lb.b, lb.n);
        lb_flush(&lb);
    }

    int32_t rc = orig ? orig(self, param, count) : -1;

    if (en) {
        (void)__atomic_add_fetch(&st->rs_hits, 1u, __ATOMIC_RELAXED);
        struct hr_lbuf lb;
        lb.n = 0u;
        lb_str(&lb, "RS_OUT rc="); lb_hex32(&lb, (uint32_t)rc);
        hr_osd_set_line2(st, lb.b, lb.n);
        lb_flush(&lb);
    }

    (void)__atomic_sub_fetch(&st->in_hook, 1u, __ATOMIC_ACQ_REL);
    return rc;
}

static int32_t hr_rec_stop_hook(void *self, void *param, uint32_t count, uint32_t flag) {
    volatile struct hr_state *st = ST;
    (void)__atomic_add_fetch(&st->in_hook, 1u, __ATOMIC_ACQ_REL);
    fn_rec_stop_t orig = st->prev_rstop;
    uint32_t en = __atomic_load_n(&st->enabled, __ATOMIC_ACQUIRE);

    if (en) {
        struct hr_lbuf lb;
        lb.n = 0u;
        lb_str(&lb, "RSTOP_IN cnt="); lb_hex8(&lb, count);
        lb_str(&lb, " f="); lb_hex8(&lb, flag);
        hr_osd_set_line2(st, lb.b, lb.n);
        if (st->osd_attached && hr_gettid() == st->osd_tid) hr_osd_apply_draw(st);
        lb_flush(&lb);
    }

    int32_t rc = orig ? orig(self, param, count, flag) : -1;

    if (en) {
        struct hr_lbuf lb;
        lb.n = 0u;
        lb_str(&lb, "RSTOP_OUT rc="); lb_hex32(&lb, (uint32_t)rc);
        hr_osd_set_status_line1(st);
        hr_osd_set_line2(st, lb.b, lb.n);
        if (st->osd_attached && hr_gettid() == st->osd_tid) hr_osd_apply_draw(st);
        lb_flush(&lb);
    }

    (void)__atomic_sub_fetch(&st->in_hook, 1u, __ATOMIC_ACQ_REL);
    return rc;
}

static int32_t hr_exit_rec_hook(void *self, void *param, uint32_t count) {
    volatile struct hr_state *st = ST;
    (void)__atomic_add_fetch(&st->in_hook, 1u, __ATOMIC_ACQ_REL);
    fn_exit_rec_t orig = st->prev_exitrec;
    uint32_t en = __atomic_load_n(&st->enabled, __ATOMIC_ACQUIRE);

    if (en) {
        struct hr_lbuf lb;
        lb.n = 0u;
        lb_str(&lb, "EXIT_IN cnt="); lb_hex8(&lb, count);
        hr_osd_set_line2(st, lb.b, lb.n);
        if (st->osd_attached && hr_gettid() == st->osd_tid) hr_osd_apply_draw(st);
        lb_flush(&lb);
    }

    int32_t rc = orig ? orig(self, param, count) : -1;

    if (en) {
        struct hr_lbuf lb;
        lb.n = 0u;
        lb_str(&lb, "EXIT_OUT rc="); lb_hex32(&lb, (uint32_t)rc);
        hr_osd_set_line2(st, lb.b, lb.n);
        if (st->osd_attached && hr_gettid() == st->osd_tid) hr_osd_apply_draw(st);
        lb_flush(&lb);
    }

    (void)__atomic_sub_fetch(&st->in_hook, 1u, __ATOMIC_ACQ_REL);
    return rc;
}

static int32_t hr_post_rec_stop_hook(void *self) {
    volatile struct hr_state *st = ST;
    (void)__atomic_add_fetch(&st->in_hook, 1u, __ATOMIC_ACQ_REL);
    fn_post_stop_t orig = st->prev_poststop;
    uint32_t en = __atomic_load_n(&st->enabled, __ATOMIC_ACQUIRE);

    if (en) {
        struct hr_lbuf lb;
        lb.n = 0u;
        lb_str(&lb, "POST_IN");
        hr_osd_set_line2(st, lb.b, lb.n);
        if (st->osd_attached && hr_gettid() == st->osd_tid) hr_osd_apply_draw(st);
        lb_flush(&lb);
    }

    int32_t rc = orig ? orig(self) : -1;

    if (en) {
        struct hr_lbuf lb;
        lb.n = 0u;
        lb_str(&lb, "POST_OUT rc="); lb_hex32(&lb, (uint32_t)rc);
        hr_osd_set_line2(st, lb.b, lb.n);
        if (st->osd_attached && hr_gettid() == st->osd_tid) hr_osd_apply_draw(st);
        lb_flush(&lb);
    }

    (void)__atomic_sub_fetch(&st->in_hook, 1u, __ATOMIC_ACQ_REL);
    return rc;
}

static int is_in_libobj_plt(uintptr_t obj_base, uintptr_t fn_addr) {
    return (fn_addr >= obj_base + LIBOBJ_PLT_LO && fn_addr < obj_base + LIBOBJ_PLT_HI);
}

static int hr_enable(void) {
    volatile struct hr_state *st = ST;

    /* v0.23: first-init zero state while preserving SMNU cfg bytes (cfg[0..4]). */
    if (st->magic != HR_STATE_MAGIC) {
        uint8_t cm = st->cfg_mode;
        uint8_t cb = st->cfg_bitrate;
        uint8_t co = st->cfg_osd;
        uint8_t ct = st->cfg_target;
        uint8_t ch = st->cfg_hd_rate;
        volatile uint8_t *p = (volatile uint8_t *)(void *)st;
        for (uint32_t i = 0u; i < sizeof(struct hr_state); i++) p[i] = 0u;
        st->cfg_mode = cm;
        st->cfg_bitrate = cb;
        st->cfg_osd = co;
        st->cfg_target = ct;
        st->cfg_hd_rate = ch;
        st->magic = HR_STATE_MAGIC;
    }

    if (!check_firmware_version()) {
        st->last_rc = -1;
        return -1;
    }

    if (scan_proc_maps(st) != 0) {
        st->last_rc = -2;
        return -2;
    }

    static const uint8_t sig_pre[12] = {
        0xb0u, 0xb5u, 0x05u, 0x46u, 0x00u, 0xafu, 0x0cu, 0x46u, 0x09u, 0x48u, 0x00u, 0x21u
    };
    static const uint8_t sig_ent[12] = {
        0x2du, 0xe9u, 0xf0u, 0x41u, 0x06u, 0x46u, 0x00u, 0xafu, 0x0du, 0x46u, 0x14u, 0x46u
    };
    static const uint8_t sig_rs[12] = {
        0x2du, 0xe9u, 0xf0u, 0x41u, 0x06u, 0x46u, 0x00u, 0xafu, 0x15u, 0x46u, 0x0cu, 0x46u
    };
    static const uint8_t sig_rstop[12] = {
        0x2du, 0xe9u, 0xf0u, 0x41u, 0x05u, 0x46u, 0x00u, 0xafu, 0x14u, 0x46u, 0x98u, 0x46u
    };
    static const uint8_t sig_exitrec[12] = {
        0x2du, 0xe9u, 0xf0u, 0x41u, 0x05u, 0x46u, 0x0cu, 0x46u, 0x00u, 0xafu, 0x00u, 0x21u
    };
    static const uint8_t sig_poststop[12] = {
        0x90u, 0xb5u, 0x83u, 0xb0u, 0x04u, 0x46u, 0x00u, 0xafu, 0x00u, 0x21u, 0x07u, 0x48u
    };
    static const uint8_t sig_setrecq[12] = {
        0xf8u, 0xb5u, 0x06u, 0x46u, 0x03u, 0x7bu, 0x00u, 0xafu, 0x0cu, 0x46u, 0x15u, 0x46u
    };

    if (!sig_eq((const void *)(st->mpr_base + LIBMPR_PRERECSTART_OFF), sig_pre, 12u) ||
        !sig_eq((const void *)(st->mpr_base + LIBMPR_ENTERREC_OFF), sig_ent, 12u) ||
        !sig_eq((const void *)(st->mpr_base + LIBMPR_RECSTART_OFF), sig_rs, 12u) ||
        !sig_eq((const void *)(st->mpr_base + LIBMPR_RECSTOP_OFF), sig_rstop, 12u) ||
        !sig_eq((const void *)(st->mpr_base + LIBMPR_EXITREC_OFF), sig_exitrec, 12u) ||
        !sig_eq((const void *)(st->mpr_base + LIBMPR_POSTRECSTOP_OFF), sig_poststop, 12u) ||
        !sig_eq((const void *)(st->mpr_base + LIBMPR_SETRECQ_OFF), sig_setrecq, 12u)) {
        st->last_rc = -3;
        return -3;
    }

    fn_pre_rec_t real_pre;
    fn_enter_rec_t real_ent;
    fn_rec_start_t real_rs;
    fn_rec_stop_t real_rstop;
    fn_exit_rec_t real_exitrec;
    fn_post_stop_t real_poststop;
    fn_set_recq_t real_setrecq;
#ifndef HR_HOST_TEST
    real_pre      = (fn_pre_rec_t)(uintptr_t)hr_make_thumb(st->mpr_base + LIBMPR_PRERECSTART_OFF);
    real_ent      = (fn_enter_rec_t)(uintptr_t)hr_make_thumb(st->mpr_base + LIBMPR_ENTERREC_OFF);
    real_rs       = (fn_rec_start_t)(uintptr_t)hr_make_thumb(st->mpr_base + LIBMPR_RECSTART_OFF);
    real_rstop    = (fn_rec_stop_t)(uintptr_t)hr_make_thumb(st->mpr_base + LIBMPR_RECSTOP_OFF);
    real_exitrec  = (fn_exit_rec_t)(uintptr_t)hr_make_thumb(st->mpr_base + LIBMPR_EXITREC_OFF);
    real_poststop = (fn_post_stop_t)(uintptr_t)hr_make_thumb(st->mpr_base + LIBMPR_POSTRECSTOP_OFF);
    real_setrecq  = (fn_set_recq_t)(uintptr_t)hr_make_thumb(st->mpr_base + LIBMPR_SETRECQ_OFF);
#else
    if (hr_host_resolve_real(st->obj_base, st->mpr_base, &real_pre, &real_ent, &real_rs,
                             &real_rstop, &real_exitrec, &real_poststop) != 0) {
        st->last_rc = -3;
        return -3;
    }
    real_setrecq = (fn_set_recq_t)0;
    (void)real_setrecq;
#endif

    fn_pre_rec_t *slot_pre = (fn_pre_rec_t *)(uintptr_t)(st->obj_base + GOT_OBJ_PRERECSTART_OFF);
    fn_enter_rec_t *slot_ent = (fn_enter_rec_t *)(uintptr_t)(st->obj_base + GOT_OBJ_ENTERREC_OFF);
    fn_rec_start_t *slot_rs = (fn_rec_start_t *)(uintptr_t)(st->obj_base + GOT_OBJ_RECSTART_OFF);
    fn_rec_stop_t *slot_rstop = (fn_rec_stop_t *)(uintptr_t)(st->obj_base + GOT_OBJ_RECSTOP_OFF);
    fn_exit_rec_t *slot_exitrec = (fn_exit_rec_t *)(uintptr_t)(st->obj_base + GOT_OBJ_EXITREC_OFF);
    fn_post_stop_t *slot_poststop = (fn_post_stop_t *)(uintptr_t)(st->obj_base + GOT_OBJ_POSTRECSTOP_OFF);
    if (!st->obj_rw_lo || st->obj_base + GOT_OBJ_SETRECQ_OFF < st->obj_rw_lo ||
        st->obj_base + GOT_OBJ_SETRECQ_OFF + sizeof(uintptr_t) > st->obj_rw_hi) {
        st->last_rc = -4;
        return -4;
    }
    fn_set_recq_t *slot_setrecq = (fn_set_recq_t *)(uintptr_t)(st->obj_base + GOT_OBJ_SETRECQ_OFF);

    fn_pre_rec_t cur_pre = *slot_pre;
    fn_enter_rec_t cur_ent = *slot_ent;
    fn_rec_start_t cur_rs = *slot_rs;
    fn_rec_stop_t cur_rstop = *slot_rstop;
    fn_exit_rec_t cur_exitrec = *slot_exitrec;
    fn_post_stop_t cur_poststop = *slot_poststop;
    fn_set_recq_t cur_setrecq = *slot_setrecq;
    if ((uintptr_t)cur_pre < 0x10000u || (uintptr_t)cur_ent < 0x10000u || (uintptr_t)cur_rs < 0x10000u ||
        (uintptr_t)cur_rstop < 0x10000u || (uintptr_t)cur_exitrec < 0x10000u || (uintptr_t)cur_poststop < 0x10000u ||
        (uintptr_t)cur_setrecq < 0x10000u) {
        st->last_rc = -4;
        return -4;
    }

    fn_pre_rec_t prev_pre = is_in_libobj_plt(st->obj_base, (uintptr_t)cur_pre) ? real_pre : cur_pre;
    fn_enter_rec_t prev_ent = is_in_libobj_plt(st->obj_base, (uintptr_t)cur_ent) ? real_ent : cur_ent;
    fn_rec_start_t prev_rs = is_in_libobj_plt(st->obj_base, (uintptr_t)cur_rs) ? real_rs : cur_rs;
    fn_rec_stop_t prev_rstop = is_in_libobj_plt(st->obj_base, (uintptr_t)cur_rstop) ? real_rstop : cur_rstop;
    fn_exit_rec_t prev_exitrec = is_in_libobj_plt(st->obj_base, (uintptr_t)cur_exitrec) ? real_exitrec : cur_exitrec;
    fn_post_stop_t prev_poststop = is_in_libobj_plt(st->obj_base, (uintptr_t)cur_poststop) ? real_poststop : cur_poststop;
#ifndef HR_HOST_TEST
    fn_set_recq_t prev_setrecq = is_in_libobj_plt(st->obj_base, (uintptr_t)cur_setrecq) ? real_setrecq : cur_setrecq;
#else
    fn_set_recq_t prev_setrecq = cur_setrecq;
#endif

    if (prev_pre == &hr_pre_rec_hook || prev_ent == &hr_enter_rec_hook || prev_rs == &hr_rec_start_hook ||
        prev_rstop == &hr_rec_stop_hook || prev_exitrec == &hr_exit_rec_hook || prev_poststop == &hr_post_rec_stop_hook ||
        prev_setrecq == &hr_setrecq_hook) {
        st->last_rc = -5;
        return -5;
    }

    st->magic = HR_STATE_MAGIC;
    st->cur_recq = 0u;
    st->in_hook = 0u;
    st->pre_hits = 0u;
    st->ent_hits = 0u;
    st->rs_hits = 0u;
    st->osd_is_crash = 0u;
    st->osd_seq = 0u;
    st->osd_drawn_seq = 0u;
    st->osd_line1[0] = '\0';
    st->osd_line2[0] = '\0';
    st->slot_pre = slot_pre;
    st->slot_ent = slot_ent;
    st->slot_rs = slot_rs;
    st->slot_rstop = slot_rstop;
    st->slot_exitrec = slot_exitrec;
    st->slot_poststop = slot_poststop;
    st->slot_obj_setrecq = slot_setrecq;
    st->prev_pre = prev_pre;
    st->prev_ent = prev_ent;
    st->prev_rs = prev_rs;
    st->prev_rstop = prev_rstop;
    st->prev_exitrec = prev_exitrec;
    st->prev_poststop = prev_poststop;
    st->prev_obj_setrecq = prev_setrecq;
    st->slot_mpr_assert = (fn_assert_fail_t *)0;
    st->slot_obj_assert = (fn_assert_fail_t *)0;
    st->slot_obj_abort = (fn_abort_t *)0;
    st->slot_obj_exit = (fn_exit_t *)0;
    st->prev_mpr_assert = (fn_assert_fail_t)0;
    st->prev_obj_assert = (fn_assert_fail_t)0;
    st->prev_obj_abort = (fn_abort_t)0;
    st->prev_obj_exit = (fn_exit_t)0;
    st->slot_obj_setpower = (fn_setpower_t *)0;
    st->slot_obj_pthkill = (fn_pthkill_t *)0;
    st->slot_obj_kill = (fn_kill_t *)0;
    st->slot_obj_poweroff = (fn_poweroff_t *)0;
    st->prev_obj_setpower = (fn_setpower_t)0;
    st->prev_obj_pthkill = (fn_pthkill_t)0;
    st->prev_obj_kill = (fn_kill_t)0;
    st->prev_obj_poweroff = (fn_poweroff_t)0;
    st->hook_mask = 0u;

    /* v0.20: OSD Banner defaults Off (cfg_osd==0) -> DO NOT create or attach any
     * OSD overlay/ticker widget. Only opt-in (cfg_osd==1) creates widgets. */
    st->osd_init_rc = 0;
    if (__atomic_load_n(&st->cfg_osd, __ATOMIC_ACQUIRE) != 0u) {
        (void)hr_osd_init(st);
    }

    __atomic_store_n(&st->enabled, 1u, __ATOMIC_RELEASE);
    dsb_sy();

    /* v0.20: assert/abort/exit GOT slots and crash signals are left untouched. */
    /* v0.20: power/kill/pthread_kill GOT hooks were removed completely. They used to
     * intercept alarm/power/error recovery events and park threads for 2 hours. */
    /* v0.22: libmpr MprIfCallback .bss slot (0x00ce976c) and libObj PlayMovie GOT
     * slot (0x013d154c) are NEVER hooked or modified. The old PlayMovie GOT hook
     * jumped into libObj's PLT lazy-resolver without r12/lr setup -> playback freeze. */

    /* Apply mode-dependent libmpr (5-site) / RTOS patches before activating GOT hooks */
    hr_sync_patches(st);

    *slot_pre = &hr_pre_rec_hook;
    *slot_ent = &hr_enter_rec_hook;
    *slot_rs  = &hr_rec_start_hook;
    *slot_rstop = &hr_rec_stop_hook;
    *slot_exitrec = &hr_exit_rec_hook;
    *slot_poststop = &hr_post_rec_stop_hook;
    *slot_setrecq = &hr_setrecq_hook;
    dsb_sy();
    isb_sy();

    st->hook_mask |= (7u | 0x700u | 0x20000u);
    st->last_rc = 0;

    hr_osd_set_line2(st, "READY - press REC to test", 25u);
    if (st->osd_attached && st->cfg_osd != 0u && hr_osd_on_ui_thread(st)) {
        hr_osd_apply_draw(st);
    }

    struct hr_lbuf lb;
    lb.n = 0u;
    lb_str(&lb, "EN23 m="); lb_hex8(&lb, st->cfg_mode);
    lb_str(&lb, " t="); lb_hex8(&lb, st->cfg_target);
    lb_str(&lb, " hd="); lb_hex8(&lb, st->cfg_hd_rate);
    lb_str(&lb, " osd="); lb_hex8(&lb, st->cfg_osd);
    lb_str(&lb, " av="); lb_hex8(&lb, st->av_prof_patched);
    lb_str(&lb, " ro="); lb_hex8(&lb, st->rodata_patched);
    lb_str(&lb, " cb="); lb_hex8(&lb, st->cb_text_patched);
    lb_str(&lb, " rt="); lb_hex8(&lb, st->rtos_patched);
    lb_str(&lb, " osd="); lb_hex32(&lb, (uint32_t)st->osd_init_rc);
    lb_str(&lb, " rrc="); lb_hex32(&lb, (uint32_t)st->rtos_rc);
    lb_str(&lb, " mb="); lb_hex32(&lb, (uint32_t)st->mpr_base);
    lb_flush(&lb);
    return 0;
}

static int hr_disable(void) {
    volatile struct hr_state *st = ST;
    if (st->magic != HR_STATE_MAGIC) {
        return 0;
    }

    __atomic_store_n(&st->enabled, 0u, __ATOMIC_RELEASE);
    dmb_ish();

    uint32_t mask = st->hook_mask;
    if ((mask & 1u) && st->slot_pre && *st->slot_pre == &hr_pre_rec_hook && st->prev_pre) {
        *st->slot_pre = st->prev_pre;
        mask &= ~1u;
    }
    if ((mask & 2u) && st->slot_ent && *st->slot_ent == &hr_enter_rec_hook && st->prev_ent) {
        *st->slot_ent = st->prev_ent;
        mask &= ~2u;
    }
    if ((mask & 4u) && st->slot_rs && *st->slot_rs == &hr_rec_start_hook && st->prev_rs) {
        *st->slot_rs = st->prev_rs;
        mask &= ~4u;
    }
    if ((mask & 0x100u) && st->slot_rstop && *st->slot_rstop == &hr_rec_stop_hook && st->prev_rstop) {
        *st->slot_rstop = st->prev_rstop;
        mask &= ~0x100u;
    }
    if ((mask & 0x200u) && st->slot_exitrec && *st->slot_exitrec == &hr_exit_rec_hook && st->prev_exitrec) {
        *st->slot_exitrec = st->prev_exitrec;
        mask &= ~0x200u;
    }
    if ((mask & 0x400u) && st->slot_poststop && *st->slot_poststop == &hr_post_rec_stop_hook && st->prev_poststop) {
        *st->slot_poststop = st->prev_poststop;
        mask &= ~0x400u;
    }
    if ((mask & 0x20000u) && st->slot_obj_setrecq && *st->slot_obj_setrecq == &hr_setrecq_hook && st->prev_obj_setrecq) {
        *st->slot_obj_setrecq = st->prev_obj_setrecq;
        mask &= ~0x20000u;
    }
    dsb_sy();
    isb_sy();

    hr_quiesce(st);
    st->hook_mask = mask;

    /* Tear down OSD widgets only on UI thread; off-thread disable just hides next frame. */
    if (st->osd_attached) {
        if (hr_osd_on_ui_thread(st)) {
            hr_osd_teardown(st);
        } else {
            st->osd_visible = 0u;
        }
    }

    /* Restore libmpr (3-site) and RTOS patches cleanly */
    hr_sync_patches(st);
    st->last_rc = 0;

    struct hr_lbuf lb;
    lb.n = 0u;
    lb_str(&lb, "DIS23 pre="); lb_hex8(&lb, st->pre_hits);
    lb_str(&lb, " ent="); lb_hex8(&lb, st->ent_hits);
    lb_str(&lb, " rs="); lb_hex8(&lb, st->rs_hits);
    lb_str(&lb, " av="); lb_hex8(&lb, st->av_prof_patched);
    lb_str(&lb, " ro="); lb_hex8(&lb, st->rodata_patched);
    lb_str(&lb, " rt="); lb_hex8(&lb, st->rtos_patched);
    lb_flush(&lb);
    return 0;
}

__attribute__((section(".text.arri_life"), visibility("default"), used))
int hevc_rec_life(int enable) {
    return enable ? hr_enable() : hr_disable();
}

__attribute__((visibility("default"), used))
int hevc_rec_cfg(int reason) {
    volatile struct hr_state *st = ST;
    if (st->magic == HR_STATE_MAGIC && __atomic_load_n(&st->enabled, __ATOMIC_ACQUIRE) != 0u) {
        /* v0.20: create/destroy OSD widgets only on UI thread and only on explicit On/Off. */
        int ui = hr_osd_on_ui_thread(st);
        if (st->cfg_osd != 0u) {
            if (ui && !st->osd_attached) {
                (void)hr_osd_init(st);
            }
        } else if (st->osd_attached && ui) {
            hr_osd_teardown(st);
        } else if (st->osd_attached) {
            st->osd_visible = 0u;
        }
        hr_sync_patches(st);
        if (st->osd_attached && st->cfg_osd != 0u && ui) {
            hr_osd_apply_draw(st);
        }
    }
    struct hr_lbuf lb;
    lb.n = 0u;
    lb_str(&lb, "CFG23 r="); lb_hex8(&lb, (uint32_t)reason);
    lb_str(&lb, " osd="); lb_hex8(&lb, st->cfg_osd);
    lb_str(&lb, " m="); lb_hex8(&lb, st->cfg_mode);
    lb_str(&lb, " t="); lb_hex8(&lb, st->cfg_target);
    lb_str(&lb, " hd="); lb_hex8(&lb, st->cfg_hd_rate);
    lb_str(&lb, " av="); lb_hex8(&lb, st->av_prof_patched);
    lb_str(&lb, " ro="); lb_hex8(&lb, st->rodata_patched);
    lb_str(&lb, " cb="); lb_hex8(&lb, st->cb_text_patched);
    lb_str(&lb, " rt="); lb_hex8(&lb, st->rtos_patched);
    lb_str(&lb, " rrc="); lb_hex32(&lb, (uint32_t)st->rtos_rc);
    hr_osd_set_line2(st, lb.b, lb.n);
    if (st->osd_attached && st->cfg_osd != 0u && hr_osd_on_ui_thread(st)) {
        hr_osd_apply_draw(st);
    }
    lb_flush(&lb);
    return 0;
}
