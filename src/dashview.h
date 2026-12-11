// NapWall - command center view contract
// plain Win32 types only: shared between dashboard.c (data, input) and dashboard_render.cpp (GDI+)

#pragma once

#include <windows.h>

#define DASH_HISTORY_DAYS 60
#define DASH_TOP_APPS 5
#define DASH_LIVE_SECONDS 60
#define DASH_FEED_MAX 200

#define DASH_NET_APPS 7
#define DASH_NET_HOSTS_PER_APP 2
#define DASH_NET_HOSTS (DASH_NET_APPS * DASH_NET_HOSTS_PER_APP)
#define DASH_DETAIL_HOSTS 10
#define DASH_PALETTE_MAX 8

// pages
#define NW_PAGE_OVERVIEW 0
#define NW_PAGE_SHIELDS 1
#define NW_PAGE_APPS 2
#define NW_PAGE_TRAFFIC 3
#define NW_PAGE_NETWORK 4
#define NW_PAGE_SETTINGS 5
#define NW_PAGE_APPDETAIL 6 // opened from the applications page
#define NW_PAGE_RULES 7
#define NW_PAGE_CONNECTIONS 8
#define NW_PAGE_RULEEDIT 9 // opened from the rules page
#define NW_PAGE_COUNT 10

#define DASH_RULES_MAX 512
#define DASH_CONN_MAX 400
#define DASH_EDIT_APPS_MAX 512

// rule editor text fields
#define NW_RE_FIELD_NAME 0
#define NW_RE_FIELD_REMOTE 1
#define NW_RE_FIELD_LOCAL 2
#define NW_RE_FIELD_SEARCH 3 // program filter
#define NW_RE_FIELD_COUNT 4
#define NW_RE_FIELD_CCH 260

// sidebar actions (after the pages)
#define NW_NAV_CONSOLE 20
#define NW_NAV_EXIT 21

// buttons (NW_HIT_ACTION index)
#define NW_ACT_COPY_HOST 0
#define NW_ACT_HOST_APP 1
#define NW_ACT_ONBOARD_CONTINUE 2
#define NW_ACT_ONBOARD_SKIP 3
#define NW_ACT_CHANGE_PASSWORD 4
#define NW_ACT_CLASSIC_SETTINGS 5
#define NW_ACT_CLASSIC_CONSOLE 6
#define NW_ACT_RUN_SETUP 7
#define NW_ACT_PALETTE 8
#define NW_ACT_ADD_APP 9
#define NW_ACT_REMOVE_APP 10
#define NW_ACT_OPEN_FOLDER 11
#define NW_ACT_NEW_RULE 12
#define NW_ACT_APP_RULE 13 // new rule for the program on the detail page

// settings switches (NW_HIT_SETTING index)
#define NW_SET_LOCK 0
#define NW_SET_NOTIFY 1
#define NW_SET_SOUND 2
#define NW_SET_SILENT 3
#define NW_SET_TRAY 4
#define NW_SET_AUTORUN 5
#define NW_SET_STARTMIN 6
#define NW_SET_LOG 7

// settings sections
#define NW_SECTION_GENERAL 0
#define NW_SECTION_NOTIFY 1
#define NW_SECTION_LOCK 2
#define NW_SECTION_BLOCKLIST 3
#define NW_SECTION_COUNT 4

// palette groups / icons
#define NW_PAL_GROUP_APPS 0
#define NW_PAL_GROUP_SHIELDS 1
#define NW_PAL_GROUP_GOTO 2

#define NW_PAL_ICON_BLOCK 0
#define NW_PAL_ICON_ALLOW 1
#define NW_PAL_ICON_SHIELD 2
#define NW_PAL_ICON_GOTO 3
#define NW_PAL_ICON_PANIC 4

// shields
#define NW_SHIELD_CORE 0 // firewall filtering
#define NW_SHIELD_PANIC 1 // lockdown: block everything
#define NW_SHIELD_STEALTH 2 // stealth mode (drop unsolicited)
#define NW_SHIELD_BOOT 3 // boot-time filters
#define NW_SHIELD_LATERAL 4 // block worm / lateral movement ports inbound
#define NW_SHIELD_DNS 5 // dns leak & encrypted dns bypass guard
#define NW_SHIELD_TELEMETRY 6 // telemetry blocklist
#define NW_SHIELD_WATCHDOG 7 // self-heal when filters are removed
#define NW_SHIELD_LOCK 8 // password lock
#define NW_SHIELD_COUNT 9

// hit test kinds
#define NW_HIT_NONE 0
#define NW_HIT_CAPTION 1
#define NW_HIT_MIN 2
#define NW_HIT_MAX 3
#define NW_HIT_CLOSE 4
#define NW_HIT_NAV 5 // index = page or NW_NAV_*
#define NW_HIT_PANIC 6
#define NW_HIT_SHIELD 7 // index = shield
#define NW_HIT_APP_TOGGLE 8 // index = row
#define NW_HIT_APP_ROW 9 // index = row
#define NW_HIT_FILTER 10 // index = 0 all, 1 allowed, 2 blocked
#define NW_HIT_SEARCH 11
#define NW_HIT_STATUS 12 // status chip in the title bar
#define NW_HIT_GOTO 13 // index = page
#define NW_HIT_HOST 14 // index = network host
#define NW_HIT_BACK 15
#define NW_HIT_DETAIL_MODE 16 // index = 0 allow, 1 block
#define NW_HIT_ACTION 17 // index = NW_ACT_*
#define NW_HIT_PALETTE_ITEM 18 // index = palette row
#define NW_HIT_PALETTE_SHADE 19 // click outside closes the palette
#define NW_HIT_PALETTE_BOX 20 // swallows clicks inside the palette
#define NW_HIT_LEVEL 21 // index = onboarding level
#define NW_HIT_SETTING 22 // index = NW_SET_*
#define NW_HIT_DETAIL_ROW 23 // index = row in the detail page list
#define NW_HIT_SECTION 24 // index = NW_SECTION_*
#define NW_HIT_RULE_TOGGLE 25 // index = rule row
#define NW_HIT_RULE_TAB 26 // index = 0 your rules, 1 built-in
#define NW_HIT_CONN_CLOSE 27 // index = connection row
#define NW_HIT_CONN_ROW 28 // index = connection row
#define NW_HIT_BLOCKLIST 29 // index = list * 3 + state (0 off, 1 allow, 2 block)
#define NW_HIT_RULE_ROW 30 // index = rule row, opens the editor
#define NW_HIT_RE_FIELD 31 // index = NW_RE_FIELD_*
#define NW_HIT_RE_PROTO 32 // index = 0 any, 1 tcp, 2 udp, 3 icmp
#define NW_HIT_RE_DIR 33 // index = 0 out, 1 in, 2 both
#define NW_HIT_RE_ACTION 34 // index = 0 allow, 1 block
#define NW_HIT_RE_APP 35 // index = program row
#define NW_HIT_RE_ENABLE 36
#define NW_HIT_RE_SAVE 37
#define NW_HIT_RE_CANCEL 38
#define NW_HIT_RE_DELETE 39
#define NW_HIT_RE_ALLAPPS 40 // clears the program list (rule applies to every program)

typedef struct _DASH_EDIT_APP
{
	WCHAR name[80];
	ULONG_PTR app_hash;
	BOOL is_checked;
} DASH_EDIT_APP, *PDASH_EDIT_APP;

typedef struct _DASH_RULE_EDIT
{
	WCHAR fields[NW_RE_FIELD_COUNT][NW_RE_FIELD_CCH];
	INT protocol; // 0 any, 1 tcp, 2 udp, 3 icmp, -1 other (kept)
	INT direction; // 0 out, 1 in, 2 both
	BOOL is_block;
	BOOL is_enabled;
	BOOL is_new;
	BOOL is_readonly; // built-in: only on/off can change
	INT error_field; // -1 = none
	WCHAR error[128];
	const DASH_EDIT_APP *apps; // filtered by the search field
	ULONG app_count;
	ULONG checked_count; // 0 = applies to every program
} DASH_RULE_EDIT, *PDASH_RULE_EDIT;

typedef struct _DASH_RULE_ROW
{
	WCHAR name[80];
	WCHAR detail[128];
	ULONG_PTR rule_idx;
	ULONG app_count;
	BOOL is_enabled;
	BOOL is_block;
	BOOL is_readonly;
} DASH_RULE_ROW, *PDASH_RULE_ROW;

typedef struct _DASH_CONN_ROW
{
	WCHAR app[80];
	WCHAR remote[96];
	WCHAR local[64];
	WCHAR proto[12];
	WCHAR state[24];
	ULONG_PTR app_hash;
	ULONG_PTR net_hash;
	BOOL can_close;
} DASH_CONN_ROW, *PDASH_CONN_ROW;

typedef struct _DASH_NET_APP
{
	WCHAR name[80];
	ULONG count;
	ULONG blocked;
} DASH_NET_APP, *PDASH_NET_APP;

typedef struct _DASH_NET_HOST
{
	WCHAR remote[80]; // address:port
	WCHAR app[80];
	WCHAR proto[10];
	WCHAR last_time[12];
	ULONG count;
	ULONG blocked;
	INT app_index; // into net_apps
	BOOL is_inbound;
	BOOL is_blocked; // most attempts were blocked
} DASH_NET_HOST, *PDASH_NET_HOST;

typedef struct _DASH_PALETTE_ITEM
{
	WCHAR title[112];
	WCHAR hint[48];
	INT group;
	INT icon;
	INT match_start; // -1 = no highlight
	INT match_length;
	BOOL is_on; // hint shows a state
} DASH_PALETTE_ITEM, *PDASH_PALETTE_ITEM;

typedef struct _DASH_TOP_APP
{
	WCHAR name[96];
	ULONG count;
} DASH_TOP_APP, *PDASH_TOP_APP;

typedef struct _DASH_APP_ROW
{
	WCHAR name[80];
	WCHAR path[200];
	ULONG_PTR app_hash;
	BOOL is_enabled;
	BOOL is_system;
} DASH_APP_ROW, *PDASH_APP_ROW;

typedef struct _DASH_FEED_ROW
{
	WCHAR time[12];
	WCHAR app[80];
	WCHAR remote[80];
	WCHAR proto[10];
	BOOL is_allow;
	BOOL is_inbound;
} DASH_FEED_ROW, *PDASH_FEED_ROW;

typedef struct _DASH_UI
{
	INT page;
	INT hover_kind;
	INT hover_index;
	INT press_kind;

	INT apps_filter;
	WCHAR search[64];
	BOOL is_searchfocus;

	FLOAT scroll[NW_PAGE_COUNT]; // pixels

	BOOL is_maximized;
	BOOL is_active;

	WCHAR toast[160];
	FLOAT toast_alpha; // 0..1

	FLOAT page_anim; // 0..1 since the last page switch

	// command palette (Ctrl+K)
	BOOL is_palette;
	WCHAR palette_query[64];
	INT palette_sel;

	// first run
	BOOL is_onboarding;
	INT onboard_level; // 0 relaxed, 1 balanced, 2 fortress

	INT settings_section;

	INT rules_tab; // 0 your rules, 1 built-in

	INT edit_focus; // rule editor text field with the caret, -1 = none
} DASH_UI, *PDASH_UI;

typedef struct _DASH_SNAPSHOT
{
	ULONG days[DASH_HISTORY_DAYS]; // blocked connections per day, [0] = today

	ULONG week_total;
	ULONG prev_week_total;
	ULONG month_total;
	ULONG prev_month_total;

	ULONG apps_total;
	ULONG apps_allowed;
	ULONG apps_blocked;
	ULONG rules_total;

	ULONG session_blocked;
	ULONG session_allowed;

	ULONG live[DASH_LIVE_SECONDS]; // blocked per second, [DASH_LIVE_SECONDS - 1] = now
	ULONG live_total; // blocked in the last minute

	DASH_TOP_APP top[DASH_TOP_APPS];
	ULONG top_count;

	INT weekday_today; // 0 = Sunday .. 6 = Saturday
	BOOL is_filtering;
	BOOL is_applying;

	// shields
	BOOL shields[NW_SHIELD_COUNT];
	ULONG score; // 0..100
	ULONG heal_count;

	// applications page (filtered view)
	const DASH_APP_ROW *apps;
	ULONG app_count;
	ULONG filter_counts[3]; // all, allowed, blocked

	// traffic page, newest first
	const DASH_FEED_ROW *feed;
	ULONG feed_count;

	// network map (built from the feed)
	DASH_NET_APP net_apps[DASH_NET_APPS];
	ULONG net_app_count;
	DASH_NET_HOST net_hosts[DASH_NET_HOSTS];
	ULONG net_host_count;
	ULONG net_distinct_hosts;
	ULONG net_blocked_hosts;
	INT net_selected; // into net_hosts, -1 = none

	// application detail
	BOOL has_detail;
	DASH_APP_ROW detail;
	INT detail_row; // into apps, -1 = not in the current view
	WCHAR detail_signer[96]; // empty = not signed
	ULONG detail_seen;
	ULONG detail_blocked;
	ULONG detail_host_total;
	DASH_NET_HOST detail_hosts[DASH_DETAIL_HOSTS];
	ULONG detail_host_count;

	// command palette
	DASH_PALETTE_ITEM palette[DASH_PALETTE_MAX];
	ULONG palette_count;

	// settings
	BOOL set_notify;
	BOOL set_sound;
	BOOL set_silent;
	BOOL set_tray;
	BOOL set_autorun;
	BOOL set_startmin;
	BOOL set_log;
	INT blocklist[3]; // spy, update, extra: 0 off, 1 allow, 2 block

	// rules page
	const DASH_RULE_ROW *rules;
	ULONG rule_count;
	ULONG rule_counts[2]; // yours, built-in

	// connections page
	const DASH_CONN_ROW *conns;
	ULONG conn_count;

	// rule editor
	const DASH_RULE_EDIT *edit;
} DASH_SNAPSHOT, *PDASH_SNAPSHOT;

// new-app alert (drawn with the same renderer)
#define NW_ALERT_W 420
#define NW_ALERT_H 216

#define NW_AHIT_NONE 0
#define NW_AHIT_CLOSE 1
#define NW_AHIT_ALLOW 2
#define NW_AHIT_ALLOW_FOR 3
#define NW_AHIT_BLOCK 4
#define NW_AHIT_RULES 5
#define NW_AHIT_KILL 6
#define NW_AHIT_NEXT 7
#define NW_AHIT_APP 8

typedef struct _NW_ALERT_VIEW
{
	WCHAR app[96];
	WCHAR signer[96]; // empty = not signed
	WCHAR target[128]; // host or address
	WCHAR port[48];
	WCHAR direction[32];
	WCHAR time[48];
	BOOL is_ready; // safety delay passed, buttons work
	BOOL is_signloading;
	BOOL has_next;
	BOOL is_panic; // blocked by panic lockdown
	BOOL is_killed;
	INT hover; // NW_AHIT_*
	INT press;
} NW_ALERT_VIEW, *PNW_ALERT_VIEW;

#ifdef __cplusplus
extern "C" {
#endif

VOID NwAlert_Render (
	_In_ HDC hdc,
	_In_ INT width,
	_In_ INT height,
	_In_ UINT dpi,
	_In_ const NW_ALERT_VIEW *view
);

INT NwAlert_HitTest (
	_In_ INT x,
	_In_ INT y
);

// client rectangle of a drawn part (NW_AHIT_*), or of the program tile (-1)
BOOL NwAlert_GetRect (
	_In_ INT part,
	_Out_ PRECT rect
);

BOOL NwDash_Startup (VOID);

VOID NwDash_Shutdown (VOID);

// anim: 0.0 .. 1.0 intro progress, pulse: free running phase in seconds
VOID NwDash_Render (
	_In_ HDC hdc,
	_In_ INT width,
	_In_ INT height,
	_In_ UINT dpi,
	_In_ const DASH_SNAPSHOT *snap,
	_In_ const DASH_UI *ui,
	_In_ FLOAT anim,
	_In_ FLOAT pulse
);

// uses the hot regions recorded by the last render
INT NwDash_HitTest (
	_In_ INT x,
	_In_ INT y,
	_Out_ PINT out_index
);

// maximum scroll offset (pixels) of a page, from the last render
FLOAT NwDash_GetScrollMax (
	_In_ INT page
);

#ifdef __cplusplus
}
#endif
