// NapWall - command center
// Statistics engine (fed by the WFP log pipeline), data caches for the pages and
// the borderless main window. All drawing lives in dashboard_render.cpp.

#include "global.h"

#define DASH_CLASS_NAME L"NapWallCommandCenter"
#define DASH_CONFIG_KEY L"DashboardHistory"
#define DASH_TRACKED_APPS 64

#define DASH_TIMER_FRAME 1
#define DASH_TIMER_REFRESH 2

#define DASH_FRAME_MS 40
#define DASH_ANIM_DURATION_MS 900.0f
#define DASH_PAGE_ANIM_MS 380.0f
#define DASH_TOAST_MS 3200
#define DASH_SAVE_INTERVAL 300 // seconds

typedef struct _DASH_APP_COUNTER
{
	ULONG_PTR app_hash;
	ULONG count;
	BOOLEAN is_used;
} DASH_APP_COUNTER, *PDASH_APP_COUNTER;

typedef struct _DASH_STATE
{
	ULONG64 day_index; // local day number of days[0]
	ULONG days[DASH_HISTORY_DAYS];

	ULONG session_blocked;
	ULONG session_allowed;

	ULONG64 live_stamp[DASH_LIVE_SECONDS];
	ULONG live_count[DASH_LIVE_SECONDS];

	DASH_APP_COUNTER apps[DASH_TRACKED_APPS];

	DASH_FEED_ROW feed[DASH_FEED_MAX]; // ring buffer
	ULONG feed_head; // next write position
	ULONG feed_count;

	BOOLEAN is_loaded;
	BOOLEAN is_dirty;
} DASH_STATE, *PDASH_STATE;

static DASH_STATE dash_state = {0};
static SRWLOCK dash_lock = SRWLOCK_INIT;

// ui thread only
static HWND dash_hwnd = NULL;
static BOOLEAN dash_is_classregistered = FALSE;
static BOOLEAN dash_is_rendererready = FALSE;
static BOOLEAN dash_is_tracking = FALSE;

static DASH_UI dash_ui = {0};

static ULONG64 dash_anim_start = 0;
static ULONG64 dash_open_tick = 0;
static ULONG64 dash_page_tick = 0;
static ULONG64 dash_toast_tick = 0;
static ULONG dash_refresh_ticks = 0;

// caches (ui thread only)
static PDASH_APP_ROW dash_apps_all = NULL;
static ULONG dash_apps_all_count = 0;
static ULONG dash_apps_all_capacity = 0;

static PDASH_APP_ROW dash_apps_view = NULL;
static ULONG dash_apps_view_count = 0;

static ULONG dash_filter_counts[3] = {0};

static DASH_FEED_ROW dash_feed_view[DASH_FEED_MAX];

static BOOL dash_shields[NW_SHIELD_COUNT] = {0};
static ULONG dash_score = 0;
static ULONG dash_heals = 0;
static BOOL dash_is_filtering = FALSE;

// application detail page
static ULONG_PTR dash_detail_hash = 0;
static WCHAR dash_detail_signer[96] = {0};

// network map selection (kept by key, the host list changes every frame)
static WCHAR dash_net_sel_remote[80] = {0};
static WCHAR dash_net_sel_app[80] = {0};
static DASH_NET_HOST dash_net_hosts[DASH_NET_HOSTS];
static ULONG dash_net_host_count = 0;
static INT dash_net_selected = -1;

// command palette targets, parallel to snap->palette
#define DASH_PAL_TARGET_APP 1
#define DASH_PAL_TARGET_SHIELD 2
#define DASH_PAL_TARGET_PAGE 3

typedef struct _DASH_PALETTE_TARGET
{
	INT kind;
	ULONG_PTR value;
} DASH_PALETTE_TARGET, *PDASH_PALETTE_TARGET;

static DASH_PALETTE_TARGET dash_palette_targets[DASH_PALETTE_MAX];
static ULONG dash_palette_count = 0;

#define DASH_CONFIG_ONBOARDED L"NwOnboarded"

//
// Time helpers
//

static ULONG64 _dash_getlocalday ()
{
	FILETIME utc_time;
	FILETIME local_time;
	ULARGE_INTEGER value;

	GetSystemTimeAsFileTime (&utc_time);

	if (!FileTimeToLocalFileTime (&utc_time, &local_time))
		local_time = utc_time;

	value.LowPart = local_time.dwLowDateTime;
	value.HighPart = local_time.dwHighDateTime;

	return value.QuadPart / (10000000ULL * 86400ULL);
}

static ULONG64 _dash_getsecond ()
{
	return GetTickCount64 () / 1000ULL;
}

static FLOAT _dash_easeout (
	_In_ FLOAT progress
)
{
	if (progress >= 1.0f)
		return 1.0f;

	if (progress <= 0.0f)
		return 0.0f;

	progress = 1.0f - progress;

	return 1.0f - (progress * progress * progress);
}

//
// State (caller must hold dash_lock exclusively)
//

static VOID _dash_load_locked ()
{
	PR_STRING string;
	LPWSTR ptr;
	LPWSTR end_ptr;
	ULONG64 saved_day;
	ULONG value;
	ULONG index = 0;

	dash_state.is_loaded = TRUE;
	dash_state.day_index = _dash_getlocalday ();

	// format: "<day>;<c0>,<c1>,..." where c0 is the count of <day>
	string = _r_config_getstring (DASH_CONFIG_KEY, NULL);

	if (!string)
		return;

	ptr = string->buffer;
	saved_day = wcstoull (ptr, &end_ptr, 10);

	if (end_ptr != ptr && *end_ptr == L';' && saved_day <= dash_state.day_index)
	{
		ULONG64 shift = dash_state.day_index - saved_day;

		ptr = end_ptr + 1;

		while (*ptr && index < DASH_HISTORY_DAYS)
		{
			value = wcstoul (ptr, &end_ptr, 10);

			if (end_ptr == ptr)
				break;

			if ((ULONG64)index + shift < DASH_HISTORY_DAYS)
				dash_state.days[index + (ULONG)shift] = value;

			index += 1;
			ptr = (*end_ptr == L',') ? end_ptr + 1 : end_ptr;
		}
	}

	_r_obj_dereference (string);
}

static VOID _dash_rotate_locked (
	_In_ ULONG64 today
)
{
	ULONG64 shift;

	if (!dash_state.is_loaded)
		_dash_load_locked ();

	if (today <= dash_state.day_index)
		return;

	shift = today - dash_state.day_index;

	if (shift >= DASH_HISTORY_DAYS)
	{
		RtlZeroMemory (dash_state.days, sizeof (dash_state.days));
	}
	else
	{
		MoveMemory (&dash_state.days[shift], &dash_state.days[0], (DASH_HISTORY_DAYS - (ULONG)shift) * sizeof (ULONG));
		RtlZeroMemory (&dash_state.days[0], (ULONG)shift * sizeof (ULONG));
	}

	dash_state.day_index = today;
	dash_state.is_dirty = TRUE;
}

static VOID _dash_trackapp_locked (
	_In_ ULONG_PTR app_hash
)
{
	PDASH_APP_COUNTER slot = NULL;
	PDASH_APP_COUNTER weakest = NULL;

	for (ULONG i = 0; i < DASH_TRACKED_APPS; i++)
	{
		PDASH_APP_COUNTER counter = &dash_state.apps[i];

		if (counter->is_used && counter->app_hash == app_hash)
		{
			counter->count += 1;
			return;
		}

		if (!counter->is_used)
		{
			if (!slot)
				slot = counter;
		}
		else if (!weakest || counter->count < weakest->count)
		{
			weakest = counter;
		}
	}

	// space-saving: replace the weakest entry when the table is full
	if (!slot)
		slot = weakest;

	if (!slot)
		return;

	slot->app_hash = app_hash;
	slot->count = (slot == weakest) ? weakest->count + 1 : 1;
	slot->is_used = TRUE;
}

//
// Public: event recording (log worker thread)
//

static VOID _dash_formatfeed (
	_In_ PITEM_LOG ptr_log,
	_In_opt_ PITEM_APP ptr_app,
	_Out_ PDASH_FEED_ROW row
)
{
	WCHAR address[INET6_ADDRSTRLEN + 8] = {0};
	SYSTEMTIME local_time;
	PR_STRING name;

	RtlZeroMemory (row, sizeof (DASH_FEED_ROW));

	GetLocalTime (&local_time);

	_r_str_printf (row->time, RTL_NUMBER_OF (row->time), L"%02u:%02u:%02u", local_time.wHour, local_time.wMinute, local_time.wSecond);

	// application
	_r_str_copy (row->app, RTL_NUMBER_OF (row->app), L"System");

	if (ptr_app)
	{
		name = _app_getappdisplayname (ptr_app, TRUE);

		if (name)
		{
			_r_str_copy (row->app, RTL_NUMBER_OF (row->app), name->buffer);
			_r_obj_dereference (name);
		}
	}
	else if (ptr_log->path && ptr_log->path->length)
	{
		_r_str_copy (row->app, RTL_NUMBER_OF (row->app), PathFindFileNameW (ptr_log->path->buffer));
	}

	// remote endpoint
	if (NT_SUCCESS (_app_formatip (ptr_log->af, &ptr_log->remote_addr, address, RTL_NUMBER_OF (address), FALSE)) && address[0])
	{
		if (!ptr_log->remote_port)
		{
			_r_str_copy (row->remote, RTL_NUMBER_OF (row->remote), address);
		}
		else if (ptr_log->af == AF_INET6)
		{
			_r_str_printf (row->remote, RTL_NUMBER_OF (row->remote), L"[%s]:%u", address, (ULONG)ptr_log->remote_port);
		}
		else
		{
			_r_str_printf (row->remote, RTL_NUMBER_OF (row->remote), L"%s:%u", address, (ULONG)ptr_log->remote_port);
		}
	}
	else
	{
		_r_str_copy (row->remote, RTL_NUMBER_OF (row->remote), L"\x2014");
	}

	switch (ptr_log->protocol)
	{
		case IPPROTO_TCP:
			_r_str_copy (row->proto, RTL_NUMBER_OF (row->proto), L"TCP");
			break;

		case IPPROTO_UDP:
			_r_str_copy (row->proto, RTL_NUMBER_OF (row->proto), L"UDP");
			break;

		case IPPROTO_ICMP:
			_r_str_copy (row->proto, RTL_NUMBER_OF (row->proto), L"ICMP");
			break;

		case IPPROTO_ICMPV6:
			_r_str_copy (row->proto, RTL_NUMBER_OF (row->proto), L"ICMPv6");
			break;

		case IPPROTO_IGMP:
			_r_str_copy (row->proto, RTL_NUMBER_OF (row->proto), L"IGMP");
			break;

		default:
			_r_str_printf (row->proto, RTL_NUMBER_OF (row->proto), L"%u", (ULONG)ptr_log->protocol);
			break;
	}

	row->is_allow = ptr_log->is_allow;
	row->is_inbound = (ptr_log->direction == FWP_DIRECTION_INBOUND) || ((ULONG)ptr_log->direction == FWP_DIRECTION_IN);
}

VOID _app_dashboard_recordevent (
	_In_ PITEM_LOG ptr_log,
	_In_opt_ PITEM_APP ptr_app
)
{
	DASH_FEED_ROW row;
	ULONG64 today;
	ULONG64 second;
	ULONG slot;

	// formatting happens outside of the lock
	_dash_formatfeed (ptr_log, ptr_app, &row);

	today = _dash_getlocalday ();
	second = _dash_getsecond ();

	AcquireSRWLockExclusive (&dash_lock);

	_dash_rotate_locked (today);

	dash_state.feed[dash_state.feed_head] = row;
	dash_state.feed_head = (dash_state.feed_head + 1) % DASH_FEED_MAX;

	if (dash_state.feed_count < DASH_FEED_MAX)
		dash_state.feed_count += 1;

	if (ptr_log->is_allow)
	{
		dash_state.session_allowed += 1;
	}
	else
	{
		dash_state.days[0] += 1;
		dash_state.session_blocked += 1;
		dash_state.is_dirty = TRUE;

		slot = (ULONG)(second % DASH_LIVE_SECONDS);

		if (dash_state.live_stamp[slot] != second)
		{
			dash_state.live_stamp[slot] = second;
			dash_state.live_count[slot] = 0;
		}

		dash_state.live_count[slot] += 1;

		_dash_trackapp_locked (ptr_log->app_hash);
	}

	ReleaseSRWLockExclusive (&dash_lock);
}

VOID _app_dashboard_save ()
{
	WCHAR buffer[DASH_HISTORY_DAYS * 11 + 32];
	ULONG_PTR length;
	BOOLEAN is_dirty;

	AcquireSRWLockExclusive (&dash_lock);

	_dash_rotate_locked (_dash_getlocalday ());

	is_dirty = dash_state.is_dirty;

	if (is_dirty)
	{
		_r_str_printf (buffer, RTL_NUMBER_OF (buffer), L"%" TEXT (PRIu64) L";", dash_state.day_index);

		for (ULONG i = 0; i < DASH_HISTORY_DAYS; i++)
		{
			length = wcslen (buffer);

			if (i == 0)
			{
				_r_str_printf (buffer + length, RTL_NUMBER_OF (buffer) - length, L"%" TEXT (PRIu32), dash_state.days[i]);
			}
			else
			{
				_r_str_printf (buffer + length, RTL_NUMBER_OF (buffer) - length, L",%" TEXT (PRIu32), dash_state.days[i]);
			}
		}

		dash_state.is_dirty = FALSE;
	}

	ReleaseSRWLockExclusive (&dash_lock);

	if (is_dirty)
		_r_config_setstring (DASH_CONFIG_KEY, buffer);
}

//
// Caches (ui thread)
//

static VOID _dash_refreshshields ()
{
	for (ULONG i = 0; i < NW_SHIELD_COUNT; i++)
		dash_shields[i] = _app_shields_isenabled (i);

	dash_score = _app_shields_getscore ();
	dash_heals = _app_shields_gethealcount ();
	dash_is_filtering = dash_shields[NW_SHIELD_CORE];
}

static INT __cdecl _dash_comparerows (
	_In_ const void *a,
	_In_ const void *b
)
{
	const DASH_APP_ROW *row_a = (const DASH_APP_ROW *)a;
	const DASH_APP_ROW *row_b = (const DASH_APP_ROW *)b;

	return _wcsicmp (row_a->name, row_b->name);
}

static BOOLEAN _dash_containsi (
	_In_ LPCWSTR text,
	_In_ LPCWSTR needle
)
{
	SIZE_T text_length = wcslen (text);
	SIZE_T needle_length = wcslen (needle);

	if (!needle_length)
		return TRUE;

	if (needle_length > text_length)
		return FALSE;

	for (SIZE_T i = 0; i + needle_length <= text_length; i++)
	{
		if (_wcsnicmp (text + i, needle, needle_length) == 0)
			return TRUE;
	}

	return FALSE;
}

static VOID _dash_buildview ()
{
	ULONG count = 0;

	if (!dash_apps_view || !dash_apps_all)
	{
		dash_apps_view_count = 0;
		return;
	}

	for (ULONG i = 0; i < dash_apps_all_count; i++)
	{
		PDASH_APP_ROW row = &dash_apps_all[i];

		if (dash_ui.apps_filter == 1 && !row->is_enabled)
			continue;

		if (dash_ui.apps_filter == 2 && row->is_enabled)
			continue;

		if (dash_ui.search[0] && !_dash_containsi (row->name, dash_ui.search) && !_dash_containsi (row->path, dash_ui.search))
			continue;

		dash_apps_view[count++] = *row;
	}

	dash_apps_view_count = count;
}

static VOID _dash_refreshapps ()
{
	PITEM_APP ptr_app = NULL;
	PITEM_APP *refs = NULL;
	ULONG_PTR enum_key = 0;
	ULONG refs_count = 0;
	ULONG refs_capacity = 0;
	HANDLE hheap = GetProcessHeap ();
	PR_STRING name;
	PR_STRING path;

	// collect references under the lock, read names afterwards
	_r_queuedlock_acquireshared (&lock_apps);

	while (_r_obj_enumhashtablepointer (apps_table, &ptr_app, NULL, &enum_key))
	{
		if (refs_count == refs_capacity)
		{
			ULONG new_capacity = refs_capacity ? refs_capacity * 2 : 128;
			PITEM_APP *new_refs = refs ? HeapReAlloc (hheap, 0, refs, new_capacity * sizeof (PITEM_APP)) : HeapAlloc (hheap, 0, new_capacity * sizeof (PITEM_APP));

			if (!new_refs)
				break;

			refs = new_refs;
			refs_capacity = new_capacity;
		}

		refs[refs_count++] = _r_obj_reference (ptr_app);
	}

	_r_queuedlock_releaseshared (&lock_apps);

	// grow row storage
	if (refs_count > dash_apps_all_capacity)
	{
		ULONG new_capacity = refs_count + 64;
		PDASH_APP_ROW new_all = HeapAlloc (hheap, HEAP_ZERO_MEMORY, new_capacity * sizeof (DASH_APP_ROW));
		PDASH_APP_ROW new_view = HeapAlloc (hheap, HEAP_ZERO_MEMORY, new_capacity * sizeof (DASH_APP_ROW));

		if (new_all && new_view)
		{
			if (dash_apps_all)
				HeapFree (hheap, 0, dash_apps_all);

			if (dash_apps_view)
				HeapFree (hheap, 0, dash_apps_view);

			dash_apps_all = new_all;
			dash_apps_view = new_view;
			dash_apps_all_capacity = new_capacity;
		}
		else
		{
			if (new_all)
				HeapFree (hheap, 0, new_all);

			if (new_view)
				HeapFree (hheap, 0, new_view);
		}
	}

	dash_apps_all_count = 0;
	RtlZeroMemory (dash_filter_counts, sizeof (dash_filter_counts));

	for (ULONG i = 0; i < refs_count; i++)
	{
		ptr_app = refs[i];

		if (dash_apps_all && dash_apps_all_count < dash_apps_all_capacity)
		{
			PDASH_APP_ROW row = &dash_apps_all[dash_apps_all_count++];

			RtlZeroMemory (row, sizeof (DASH_APP_ROW));

			name = _app_getappdisplayname (ptr_app, TRUE);

			if (name)
			{
				_r_str_copy (row->name, RTL_NUMBER_OF (row->name), name->buffer);
				_r_obj_dereference (name);
			}
			else
			{
				_r_str_copy (row->name, RTL_NUMBER_OF (row->name), L"Unknown");
			}

			path = ptr_app->real_path ? ptr_app->real_path : ptr_app->original_path;

			if (path)
				_r_str_copy (row->path, RTL_NUMBER_OF (row->path), path->buffer);

			row->app_hash = ptr_app->app_hash;
			row->is_enabled = ptr_app->is_enabled;
			row->is_system = _app_issystemhash (ptr_app->app_hash);

			dash_filter_counts[0] += 1;
			dash_filter_counts[row->is_enabled ? 1 : 2] += 1;
		}

		_r_obj_dereference (ptr_app);
	}

	if (refs)
		HeapFree (hheap, 0, refs);

	if (dash_apps_all_count > 1)
		qsort (dash_apps_all, dash_apps_all_count, sizeof (DASH_APP_ROW), &_dash_comparerows);

	_dash_buildview ();
}

static VOID _dash_freecaches ()
{
	HANDLE hheap = GetProcessHeap ();

	if (dash_apps_all)
		HeapFree (hheap, 0, dash_apps_all);

	if (dash_apps_view)
		HeapFree (hheap, 0, dash_apps_view);

	dash_apps_all = NULL;
	dash_apps_view = NULL;
	dash_apps_all_count = 0;
	dash_apps_view_count = 0;
	dash_apps_all_capacity = 0;
}

//
// Snapshot (ui thread, every frame)
//

static VOID _dash_resolveappname (
	_In_ ULONG_PTR app_hash,
	_Out_writes_ (length) LPWSTR buffer,
	_In_ ULONG length
)
{
	PITEM_APP ptr_app;
	PR_STRING name;

	_r_str_copy (buffer, length, L"System");

	if (!app_hash)
		return;

	ptr_app = _app_getappitem (app_hash);

	if (!ptr_app)
		return;

	name = _app_getappdisplayname (ptr_app, TRUE);

	if (name)
	{
		_r_str_copy (buffer, length, name->buffer);
		_r_obj_dereference (name);
	}

	_r_obj_dereference (ptr_app);
}

// case-insensitive position of needle in text, -1 when missing
static INT _dash_findi (
	_In_ LPCWSTR text,
	_In_ LPCWSTR needle
)
{
	SIZE_T text_length = wcslen (text);
	SIZE_T needle_length = wcslen (needle);

	if (!needle_length || needle_length > text_length)
		return -1;

	for (SIZE_T i = 0; i + needle_length <= text_length; i++)
	{
		if (_wcsnicmp (text + i, needle, needle_length) == 0)
			return (INT)i;
	}

	return -1;
}

typedef struct _DASH_PAIR
{
	const DASH_FEED_ROW *row; // newest occurrence
	ULONG count;
	ULONG blocked;
	BOOLEAN is_used;
} DASH_PAIR, *PDASH_PAIR;

static VOID _dash_fillhost (
	_Out_ PDASH_NET_HOST host,
	_In_ const DASH_PAIR *pair,
	_In_ INT app_index
)
{
	RtlZeroMemory (host, sizeof (DASH_NET_HOST));

	_r_str_copy (host->remote, RTL_NUMBER_OF (host->remote), pair->row->remote);
	_r_str_copy (host->app, RTL_NUMBER_OF (host->app), pair->row->app);
	_r_str_copy (host->proto, RTL_NUMBER_OF (host->proto), pair->row->proto);
	_r_str_copy (host->last_time, RTL_NUMBER_OF (host->last_time), pair->row->time);

	host->count = pair->count;
	host->blocked = pair->blocked;
	host->app_index = app_index;
	host->is_inbound = pair->row->is_inbound;
	host->is_blocked = (pair->blocked * 2 >= pair->count);
}

// who talked to whom, from the newest-first feed view
static VOID _dash_buildnetwork (
	_Inout_ PDASH_SNAPSHOT snap
)
{
	static DASH_PAIR pairs[DASH_FEED_MAX];
	static DASH_NET_APP apps[DASH_FEED_MAX];
	ULONG pair_count = 0;
	ULONG app_count = 0;
	ULONG host_count = 0;

	for (ULONG i = 0; i < snap->feed_count; i++)
	{
		const DASH_FEED_ROW *row = &snap->feed[i];
		ULONG j;

		for (j = 0; j < pair_count; j++)
		{
			if (_wcsicmp (pairs[j].row->app, row->app) == 0 && wcscmp (pairs[j].row->remote, row->remote) == 0)
				break;
		}

		if (j == pair_count)
		{
			pairs[j].row = row;
			pairs[j].count = 0;
			pairs[j].blocked = 0;
			pairs[j].is_used = FALSE;

			pair_count += 1;
		}

		pairs[j].count += 1;

		if (!row->is_allow)
			pairs[j].blocked += 1;

		for (j = 0; j < app_count; j++)
		{
			if (_wcsicmp (apps[j].name, row->app) == 0)
				break;
		}

		if (j == app_count)
		{
			_r_str_copy (apps[j].name, RTL_NUMBER_OF (apps[j].name), row->app);
			apps[j].count = 0;
			apps[j].blocked = 0;

			app_count += 1;
		}

		apps[j].count += 1;

		if (!row->is_allow)
			apps[j].blocked += 1;
	}

	// distinct remote endpoints
	for (ULONG i = 0; i < pair_count; i++)
	{
		BOOLEAN is_seen = FALSE;
		BOOLEAN is_blocked = (pairs[i].blocked * 2 >= pairs[i].count);

		for (ULONG j = 0; j < i; j++)
		{
			if (wcscmp (pairs[j].row->remote, pairs[i].row->remote) == 0)
			{
				is_seen = TRUE;
				break;
			}
		}

		if (!is_seen)
		{
			snap->net_distinct_hosts += 1;

			if (is_blocked)
				snap->net_blocked_hosts += 1;
		}
	}

	// busiest applications
	for (ULONG k = 0; k < DASH_NET_APPS && k < app_count; k++)
	{
		ULONG best = k;

		for (ULONG j = k + 1; j < app_count; j++)
		{
			if (apps[j].count > apps[best].count)
				best = j;
		}

		if (best != k)
		{
			DASH_NET_APP swap = apps[k];

			apps[k] = apps[best];
			apps[best] = swap;
		}

		snap->net_apps[k] = apps[k];
		snap->net_app_count = k + 1;
	}

	// busiest hosts of each application
	for (ULONG k = 0; k < snap->net_app_count; k++)
	{
		for (ULONG n = 0; n < DASH_NET_HOSTS_PER_APP; n++)
		{
			LONG best = -1;

			for (ULONG j = 0; j < pair_count; j++)
			{
				if (pairs[j].is_used || _wcsicmp (pairs[j].row->app, snap->net_apps[k].name) != 0)
					continue;

				if (best < 0 || pairs[j].count > pairs[best].count)
					best = (LONG)j;
			}

			if (best < 0 || host_count >= DASH_NET_HOSTS)
				break;

			pairs[best].is_used = TRUE;

			_dash_fillhost (&snap->net_hosts[host_count++], &pairs[best], (INT)k);
		}
	}

	snap->net_host_count = host_count;

	// keep the selection, otherwise point at the first blocked host
	snap->net_selected = -1;

	for (ULONG i = 0; i < host_count; i++)
	{
		if (wcscmp (snap->net_hosts[i].remote, dash_net_sel_remote) == 0 && _wcsicmp (snap->net_hosts[i].app, dash_net_sel_app) == 0)
		{
			snap->net_selected = (INT)i;
			break;
		}
	}

	if (snap->net_selected < 0)
	{
		for (ULONG i = 0; i < host_count; i++)
		{
			if (snap->net_hosts[i].is_blocked)
			{
				snap->net_selected = (INT)i;
				break;
			}
		}
	}

	if (snap->net_selected < 0 && host_count)
		snap->net_selected = 0;

	RtlCopyMemory (dash_net_hosts, snap->net_hosts, sizeof (dash_net_hosts));

	dash_net_host_count = host_count;
	dash_net_selected = snap->net_selected;
}

static VOID _dash_refreshsigner ()
{
	PR_STRING string = NULL;

	dash_detail_signer[0] = UNICODE_NULL;

	if (!dash_detail_hash)
		return;

	if (_app_getappinfoparam2 (dash_detail_hash, 0, INFO_SIGNATURE_STRING, &string, sizeof (string)))
	{
		if (string)
		{
			if (!_r_obj_isstringempty2 (string))
				_r_str_copy (dash_detail_signer, RTL_NUMBER_OF (dash_detail_signer), string->buffer);

			_r_obj_dereference (string);
		}
	}
}

static VOID _dash_builddetail (
	_Inout_ PDASH_SNAPSHOT snap
)
{
	static DASH_PAIR pairs[DASH_FEED_MAX];
	ULONG pair_count = 0;

	snap->detail_row = -1;

	if (!dash_detail_hash || !dash_apps_all)
		return;

	for (ULONG i = 0; i < dash_apps_all_count; i++)
	{
		if (dash_apps_all[i].app_hash == dash_detail_hash)
		{
			snap->detail = dash_apps_all[i];
			snap->has_detail = TRUE;

			break;
		}
	}

	if (!snap->has_detail)
		return;

	for (ULONG i = 0; i < dash_apps_view_count; i++)
	{
		if (dash_apps_view[i].app_hash == dash_detail_hash)
		{
			snap->detail_row = (INT)i;
			break;
		}
	}

	_r_str_copy (snap->detail_signer, RTL_NUMBER_OF (snap->detail_signer), dash_detail_signer);

	// what this application talked to (feed rows carry the display name)
	for (ULONG i = 0; i < snap->feed_count; i++)
	{
		const DASH_FEED_ROW *row = &snap->feed[i];
		ULONG j;

		if (_wcsicmp (row->app, snap->detail.name) != 0)
			continue;

		snap->detail_seen += 1;

		if (!row->is_allow)
			snap->detail_blocked += 1;

		for (j = 0; j < pair_count; j++)
		{
			if (wcscmp (pairs[j].row->remote, row->remote) == 0)
				break;
		}

		if (j == pair_count)
		{
			pairs[j].row = row;
			pairs[j].count = 0;
			pairs[j].blocked = 0;
			pairs[j].is_used = FALSE;

			pair_count += 1;
		}

		pairs[j].count += 1;

		if (!row->is_allow)
			pairs[j].blocked += 1;
	}

	snap->detail_host_total = pair_count;

	for (ULONG n = 0; n < DASH_DETAIL_HOSTS; n++)
	{
		LONG best = -1;

		for (ULONG j = 0; j < pair_count; j++)
		{
			if (!pairs[j].is_used && (best < 0 || pairs[j].count > pairs[best].count))
				best = (LONG)j;
		}

		if (best < 0)
			break;

		pairs[best].is_used = TRUE;

		_dash_fillhost (&snap->detail_hosts[snap->detail_host_count++], &pairs[best], -1);
	}
}

static VOID _dash_paladd (
	_Inout_ PDASH_SNAPSHOT snap,
	_In_ INT group,
	_In_ INT icon,
	_In_ LPCWSTR title,
	_In_ LPCWSTR hint,
	_In_ BOOL is_on,
	_In_ INT kind,
	_In_ ULONG_PTR value,
	_In_ LPCWSTR query
)
{
	PDASH_PALETTE_ITEM item;
	ULONG index = snap->palette_count;
	INT start;

	if (index >= DASH_PALETTE_MAX)
		return;

	item = &snap->palette[index];

	RtlZeroMemory (item, sizeof (DASH_PALETTE_ITEM));

	_r_str_copy (item->title, RTL_NUMBER_OF (item->title), title);
	_r_str_copy (item->hint, RTL_NUMBER_OF (item->hint), hint);

	item->group = group;
	item->icon = icon;
	item->is_on = is_on;
	item->match_start = -1;

	if (query[0])
	{
		LPCWSTR word = wcsrchr (query, L' ');

		start = _dash_findi (title, query);

		if (start >= 0)
		{
			item->match_start = start;
			item->match_length = (INT)wcslen (query);
		}
		else if (word && word[1])
		{
			start = _dash_findi (title, word + 1);

			if (start >= 0)
			{
				item->match_start = start;
				item->match_length = (INT)wcslen (word + 1);
			}
		}
	}

	dash_palette_targets[index].kind = kind;
	dash_palette_targets[index].value = value;

	snap->palette_count = index + 1;
}

static VOID _dash_buildpalette (
	_Inout_ PDASH_SNAPSHOT snap
)
{
	static const INT pages[] = {NW_PAGE_OVERVIEW, NW_PAGE_SHIELDS, NW_PAGE_APPS, NW_PAGE_TRAFFIC, NW_PAGE_NETWORK, NW_PAGE_CONNECTIONS, NW_PAGE_RULES, NW_PAGE_SETTINGS};
	static LPCWSTR page_names[] = {L"Overview", L"Shields", L"Applications", L"Live traffic", L"Network map", L"Connections", L"Rules", L"Settings"};
	static LPCWSTR shield_names[NW_SHIELD_COUNT] = {L"Firewall engine", L"Panic lockdown", L"Stealth mode", L"Boot guard", L"Worm shield", L"DNS guard", L"Telemetry blocker", L"Self-heal watchdog", L"Password lock"};

	WCHAR title[112];
	WCHAR hint[48];
	LPCWSTR query = dash_ui.palette_query;
	ULONG added;

	while (*query == L' ')
		query += 1;

	snap->palette_count = 0;

	// applications (only while searching)
	if (query[0] && dash_apps_all)
	{
		added = 0;

		for (ULONG i = 0; i < dash_apps_all_count && added < 3; i++)
		{
			PDASH_APP_ROW row = &dash_apps_all[i];

			_r_str_printf (title, RTL_NUMBER_OF (title), L"%s %s", row->is_enabled ? L"Block" : L"Allow", row->name);

			if (!_dash_containsi (title, query) && !_dash_containsi (row->name, query))
				continue;

			_dash_paladd (snap, NW_PAL_GROUP_APPS, row->is_enabled ? NW_PAL_ICON_BLOCK : NW_PAL_ICON_ALLOW, title, row->is_enabled ? L"Allowed now" : L"Blocked now", row->is_enabled, DASH_PAL_TARGET_APP, row->app_hash, query);

			added += 1;
		}
	}

	// shields (panic only while the query is empty)
	added = 0;

	for (ULONG i = 0; i < NW_SHIELD_COUNT && added < 3; i++)
	{
		BOOLEAN is_on = dash_shields[i] != FALSE;

		if (i == NW_SHIELD_PANIC)
			_r_str_copy (title, RTL_NUMBER_OF (title), is_on ? L"Lift panic lockdown" : L"Start panic lockdown");
		else
			_r_str_printf (title, RTL_NUMBER_OF (title), L"Turn %s %s", is_on ? L"off" : L"on", shield_names[i]);

		if (query[0])
		{
			if (!_dash_containsi (title, query) && !_dash_containsi (shield_names[i], query))
				continue;
		}
		else if (i != NW_SHIELD_PANIC)
		{
			continue;
		}

		_dash_paladd (snap, NW_PAL_GROUP_SHIELDS, (i == NW_SHIELD_PANIC) ? NW_PAL_ICON_PANIC : NW_PAL_ICON_SHIELD, title, (i == NW_SHIELD_PANIC) ? L"Ctrl+Alt+Shift+P" : (is_on ? L"On" : L"Off"), is_on, DASH_PAL_TARGET_SHIELD, i, query);

		added += 1;
	}

	// pages
	for (ULONG i = 0; i < RTL_NUMBER_OF (pages); i++)
	{
		_r_str_printf (title, RTL_NUMBER_OF (title), L"Go to %s", page_names[i]);

		if (query[0] && !_dash_containsi (title, query))
			continue;

		_r_str_printf (hint, RTL_NUMBER_OF (hint), L"Ctrl %" TEXT (PRIu32), i + 1);

		_dash_paladd (snap, NW_PAL_GROUP_GOTO, NW_PAL_ICON_GOTO, title, hint, FALSE, DASH_PAL_TARGET_PAGE, (ULONG_PTR)pages[i], query);
	}

	dash_palette_count = snap->palette_count;

	if (dash_ui.palette_sel >= (INT)snap->palette_count)
		dash_ui.palette_sel = snap->palette_count ? (INT)snap->palette_count - 1 : 0;

	if (dash_ui.palette_sel < 0)
		dash_ui.palette_sel = 0;
}

//
// Rules and connections caches (rebuilt a few times a second while visible)
//

static DASH_RULE_ROW dash_rules_view[DASH_RULES_MAX];
static ULONG dash_rules_count = 0;
static ULONG dash_rules_counts[2] = {0};
static ULONG64 dash_rules_tick = 0;

static DASH_CONN_ROW dash_conn_view[DASH_CONN_MAX];
static ULONG dash_conn_count = 0;
static ULONG64 dash_conn_tick = 0;

// rule editor
static DASH_RULE_EDIT dash_edit = {0};
static DASH_EDIT_APP dash_edit_all[DASH_EDIT_APPS_MAX];
static ULONG dash_edit_all_count = 0;
static DASH_EDIT_APP dash_edit_view[DASH_EDIT_APPS_MAX];
static ULONG dash_edit_view_index[DASH_EDIT_APPS_MAX]; // view row -> dash_edit_all
static ULONG_PTR dash_edit_rule_idx = SIZE_MAX; // SIZE_MAX = new rule
static UINT8 dash_edit_proto_raw = 0; // kept when the protocol is not one of the four choices
static ADDRESS_FAMILY dash_edit_af = AF_UNSPEC;
static INT dash_edit_return = NW_PAGE_RULES;

static BOOLEAN _dash_isuserrule (
	_In_ PITEM_RULE ptr_rule
)
{
	return (ptr_rule->type == DATA_RULE_USER && !ptr_rule->is_readonly);
}

static VOID _dash_refreshrules ()
{
	PITEM_RULE ptr_rule;
	PDASH_RULE_ROW row;
	SIZE_T total;
	ULONG count = 0;
	ULONG counts[2] = {0};
	BOOLEAN is_user;

	_r_queuedlock_acquireshared (&lock_rules);

	total = _r_obj_getlistsize (rules_list);

	for (SIZE_T i = 0; i < total; i++)
	{
		ptr_rule = _r_obj_getlistitem (rules_list, i);

		// blocklist entries are handled as three lists in settings
		if (!ptr_rule || ptr_rule->type == DATA_RULE_BLOCKLIST)
			continue;

		is_user = _dash_isuserrule (ptr_rule);

		counts[is_user ? 0 : 1] += 1;

		if ((dash_ui.rules_tab == 0) != is_user || count >= DASH_RULES_MAX)
			continue;

		row = &dash_rules_view[count++];

		RtlZeroMemory (row, sizeof (DASH_RULE_ROW));

		_r_str_copy (row->name, RTL_NUMBER_OF (row->name), (ptr_rule->name && ptr_rule->name->buffer[0]) ? ptr_rule->name->buffer : L"Unnamed rule");

		_r_str_printf (
			row->detail,
			RTL_NUMBER_OF (row->detail),
			L"%s%s%s \x00B7 %s \x00B7 %s",
			ptr_rule->rule_remote ? ptr_rule->rule_remote->buffer : L"any",
			ptr_rule->rule_local ? L" \x2192 " : L"",
			ptr_rule->rule_local ? ptr_rule->rule_local->buffer : L"",
			ptr_rule->protocol_str ? ptr_rule->protocol_str->buffer : L"any",
			(ptr_rule->direction == FWP_DIRECTION_INBOUND) ? L"in" : ((ptr_rule->direction == FWP_DIRECTION_OUTBOUND) ? L"out" : L"in + out")
		);

		row->rule_idx = (ULONG_PTR)i;
		row->app_count = ptr_rule->apps ? (ULONG)_r_obj_gethashtablesize (ptr_rule->apps) : 0;
		row->is_enabled = (ptr_rule->is_enabled != 0);
		row->is_block = (ptr_rule->action == FWP_ACTION_BLOCK);
		row->is_readonly = (ptr_rule->is_readonly != 0);
	}

	_r_queuedlock_releaseshared (&lock_rules);

	dash_rules_count = count;
	dash_rules_counts[0] = counts[0];
	dash_rules_counts[1] = counts[1];
	dash_rules_tick = GetTickCount64 ();
}

static VOID _dash_refreshconnections ()
{
	PITEM_NETWORK_CONTEXT context = _app_network_getcontext ();
	PITEM_NETWORK ptr_network = NULL;
	PITEM_NETWORK refs[DASH_CONN_MAX];
	ULONG_PTR hashes[DASH_CONN_MAX];
	ULONG_PTR hash_code;
	ULONG_PTR enum_key = 0;
	ULONG count = 0;

	dash_conn_tick = GetTickCount64 ();

	if (!context || !context->network_ptr)
	{
		dash_conn_count = 0;
		return;
	}

	_r_queuedlock_acquireshared (&context->lock_network);

	while (count < DASH_CONN_MAX && _r_obj_enumhashtablepointer (context->network_ptr, &ptr_network, &hash_code, &enum_key))
	{
		hashes[count] = hash_code;
		refs[count++] = _r_obj_reference (ptr_network);
	}

	_r_queuedlock_releaseshared (&context->lock_network);

	for (ULONG i = 0; i < count; i++)
	{
		PDASH_CONN_ROW row = &dash_conn_view[i];
		PR_STRING string;
		LPCWSTR state;

		ptr_network = refs[i];

		RtlZeroMemory (row, sizeof (DASH_CONN_ROW));

		_dash_resolveappname (ptr_network->app_hash, row->app, RTL_NUMBER_OF (row->app));

		string = _app_formataddress (ptr_network->af, 0, &ptr_network->remote_addr, ptr_network->remote_port, 0);

		if (string)
		{
			_r_str_copy (row->remote, RTL_NUMBER_OF (row->remote), string->buffer);
			_r_obj_dereference (string);
		}

		string = _app_formataddress (ptr_network->af, 0, &ptr_network->local_addr, ptr_network->local_port, 0);

		if (string)
		{
			_r_str_copy (row->local, RTL_NUMBER_OF (row->local), string->buffer);
			_r_obj_dereference (string);
		}

		_r_str_copy (row->proto, RTL_NUMBER_OF (row->proto), ptr_network->protocol_str ? ptr_network->protocol_str->buffer : L"\x2014");

		state = _app_db_getconnectionstatename (ptr_network->state);

		if (state)
			_r_str_copy (row->state, RTL_NUMBER_OF (row->state), state);
		else if (ptr_network->protocol == IPPROTO_UDP)
			_r_str_copy (row->state, RTL_NUMBER_OF (row->state), L"Listening");

		row->app_hash = ptr_network->app_hash;
		row->net_hash = hashes[i];
		row->can_close = (ptr_network->af == AF_INET && ptr_network->state == MIB_TCP_STATE_ESTAB);

		_r_obj_dereference (ptr_network);
	}

	dash_conn_count = count;
}

static VOID _dash_buildsnapshot (
	_Out_ PDASH_SNAPSHOT snap
)
{
	DASH_APP_COUNTER top[DASH_TOP_APPS] = {0};
	SYSTEMTIME local_time;
	ULONG64 second;
	ULONG top_count = 0;

	RtlZeroMemory (snap, sizeof (DASH_SNAPSHOT));

	second = _dash_getsecond ();

	AcquireSRWLockExclusive (&dash_lock);

	_dash_rotate_locked (_dash_getlocalday ());

	RtlCopyMemory (snap->days, dash_state.days, sizeof (snap->days));

	snap->session_blocked = dash_state.session_blocked;
	snap->session_allowed = dash_state.session_allowed;

	// live seconds window, oldest first
	for (ULONG i = 0; i < DASH_LIVE_SECONDS; i++)
	{
		ULONG64 wanted = second - (DASH_LIVE_SECONDS - 1 - i);
		ULONG slot = (ULONG)(wanted % DASH_LIVE_SECONDS);

		if (dash_state.live_stamp[slot] == wanted)
		{
			snap->live[i] = dash_state.live_count[slot];
			snap->live_total += dash_state.live_count[slot];
		}
	}

	// pick top blocked apps (insertion into a tiny sorted array)
	for (ULONG i = 0; i < DASH_TRACKED_APPS; i++)
	{
		PDASH_APP_COUNTER counter = &dash_state.apps[i];
		ULONG pos;

		if (!counter->is_used || !counter->count)
			continue;

		pos = top_count;

		while (pos > 0 && top[pos - 1].count < counter->count)
		{
			if (pos < DASH_TOP_APPS)
				top[pos] = top[pos - 1];

			pos -= 1;
		}

		if (pos < DASH_TOP_APPS)
		{
			top[pos] = *counter;

			if (top_count < DASH_TOP_APPS)
				top_count += 1;
		}
	}

	// traffic feed, newest first
	for (ULONG i = 0; i < dash_state.feed_count; i++)
	{
		ULONG index = (dash_state.feed_head + DASH_FEED_MAX - 1 - i) % DASH_FEED_MAX;

		dash_feed_view[i] = dash_state.feed[index];
	}

	snap->feed = dash_feed_view;
	snap->feed_count = dash_state.feed_count;

	ReleaseSRWLockExclusive (&dash_lock);

	for (ULONG i = 0; i < 7; i++)
	{
		snap->week_total += snap->days[i];
		snap->prev_week_total += snap->days[i + 7];
	}

	for (ULONG i = 0; i < 30; i++)
	{
		snap->month_total += snap->days[i];
		snap->prev_month_total += snap->days[i + 30];
	}

	// names are resolved outside of our lock (app lookup takes its own lock)
	for (ULONG i = 0; i < top_count; i++)
	{
		_dash_resolveappname (top[i].app_hash, snap->top[i].name, RTL_NUMBER_OF (snap->top[i].name));
		snap->top[i].count = top[i].count;
	}

	snap->top_count = top_count;

	// cached application state
	snap->apps_total = dash_filter_counts[0];
	snap->apps_allowed = dash_filter_counts[1];
	snap->apps_blocked = dash_filter_counts[2];

	snap->apps = dash_apps_view;
	snap->app_count = dash_apps_view_count;

	RtlCopyMemory (snap->filter_counts, dash_filter_counts, sizeof (snap->filter_counts));

	_r_queuedlock_acquireshared (&lock_rules);
	snap->rules_total = (ULONG)_r_obj_getlistsize (rules_list);
	_r_queuedlock_releaseshared (&lock_rules);

	GetLocalTime (&local_time);

	snap->weekday_today = local_time.wDayOfWeek;
	snap->is_filtering = dash_is_filtering;
	snap->is_applying = _wfp_isfiltersapplying ();

	RtlCopyMemory (snap->shields, dash_shields, sizeof (snap->shields));

	snap->score = dash_score;
	snap->heal_count = dash_heals;

	// page specific data
	if (dash_ui.page == NW_PAGE_NETWORK)
		_dash_buildnetwork (snap);

	if (dash_ui.page == NW_PAGE_APPDETAIL)
		_dash_builddetail (snap);

	if (dash_ui.is_palette)
		_dash_buildpalette (snap);

	if (dash_ui.page == NW_PAGE_SETTINGS)
	{
		snap->set_notify = _r_config_getboolean (L"IsNotificationsEnabled", TRUE);
		snap->set_sound = _r_config_getboolean (L"IsNotificationsSound", TRUE);
		snap->set_silent = _r_config_getboolean (L"IsNotificationsFullscreenSilentMode", TRUE);
		snap->set_tray = _r_config_getboolean (L"IsNotificationsOnTray", FALSE);
		snap->set_autorun = _r_autorun_isenabled ();
		snap->set_startmin = _r_config_getboolean (L"IsStartMinimized", FALSE);
		snap->set_log = _r_config_getboolean (L"IsLogEnabled", FALSE);

		snap->blocklist[0] = _r_calc_clamp (_r_config_getlong (L"BlocklistSpyState", 2), 0, 2);
		snap->blocklist[1] = _r_calc_clamp (_r_config_getlong (L"BlocklistUpdateState", 0), 0, 2);
		snap->blocklist[2] = _r_calc_clamp (_r_config_getlong (L"BlocklistExtraState", 0), 0, 2);
	}

	if (dash_ui.page == NW_PAGE_RULES)
	{
		if (!dash_rules_tick || GetTickCount64 () - dash_rules_tick > 1000)
			_dash_refreshrules ();

		snap->rules = dash_rules_view;
		snap->rule_count = dash_rules_count;
		snap->rule_counts[0] = dash_rules_counts[0];
		snap->rule_counts[1] = dash_rules_counts[1];
	}

	if (dash_ui.page == NW_PAGE_RULEEDIT)
		snap->edit = &dash_edit;

	if (dash_ui.page == NW_PAGE_CONNECTIONS)
	{
		if (!dash_conn_tick || GetTickCount64 () - dash_conn_tick > 1500)
			_dash_refreshconnections ();

		snap->conns = dash_conn_view;
		snap->conn_count = dash_conn_count;
	}
}

//
// Actions
//

VOID _app_dashboard_toast (
	_In_ LPCWSTR text
)
{
	_r_str_copy (dash_ui.toast, RTL_NUMBER_OF (dash_ui.toast), text);

	dash_toast_tick = GetTickCount64 ();

	if (dash_hwnd)
		InvalidateRect (dash_hwnd, NULL, FALSE);
}

static VOID _dash_setpage (
	_In_ INT page
)
{
	if (page < 0 || page >= NW_PAGE_COUNT)
		return;

	if (dash_ui.page != page)
	{
		dash_ui.page = page;
		dash_page_tick = GetTickCount64 ();
	}

	dash_ui.is_searchfocus = (page == NW_PAGE_APPS) ? dash_ui.is_searchfocus : FALSE;

	if (page == NW_PAGE_APPS)
		_dash_refreshapps ();

	if (page == NW_PAGE_RULES)
		dash_rules_tick = 0;

	if (page != NW_PAGE_RULEEDIT)
		dash_ui.edit_focus = -1;

	if (page == NW_PAGE_CONNECTIONS)
		dash_conn_tick = 0;
}

static VOID _dash_toggleapp (
	_In_ HWND hwnd,
	_In_ ULONG_PTR app_hash
)
{
	HWND hmain = _r_app_gethwnd ();
	PITEM_APP ptr_app;
	PR_LIST rules;
	PR_STRING name;
	BOOLEAN new_val;
	WCHAR message[160];

	if (!app_hash)
		return;

	ptr_app = _app_getappitem (app_hash);

	if (!ptr_app)
		return;

	new_val = !ptr_app->is_enabled;

	// giving an application network access weakens protection
	if (new_val && !_app_shields_verify (hwnd, L"Enter your password to allow this application."))
	{
		_r_obj_dereference (ptr_app);
		return;
	}

	if (!new_val)
	{
		_app_timer_reset (hmain, ptr_app);
	}
	else
	{
		_app_notify_freeobject (NULL, ptr_app);
	}

	ptr_app->is_enabled = new_val;

	name = _app_getappdisplayname (ptr_app, TRUE);

	_r_str_printf (message, RTL_NUMBER_OF (message), L"%s %s", name ? name->buffer : L"Application", new_val ? L"is now allowed" : L"is now blocked");

	if (name)
		_r_obj_dereference (name);

	// the list takes over our reference
	rules = _r_obj_createlist_ex (2, &_r_obj_dereference);

	_r_obj_addlistitem (rules, ptr_app);

	if (_wfp_isfiltersinstalled ())
		_wfp_create3filters (_wfp_getenginehandle (), rules, DBG_ARG, FALSE);

	_r_obj_dereference (rules);

	if (hmain)
	{
		_app_listview_updateby_param (hmain, app_hash, PR_SETITEM_UPDATE, TRUE);
		_app_profile_save (hmain);
	}

	_dash_refreshapps ();
	_dash_refreshshields ();

	_app_dashboard_toast (message);
}

static VOID _dash_copytext (
	_In_ HWND hwnd,
	_In_ LPCWSTR text
)
{
	SIZE_T size = (wcslen (text) + 1) * sizeof (WCHAR);
	HGLOBAL hmem;
	LPWSTR ptr;

	if (!OpenClipboard (hwnd))
		return;

	EmptyClipboard ();

	hmem = GlobalAlloc (GMEM_MOVEABLE, size);

	if (hmem)
	{
		ptr = GlobalLock (hmem);

		if (ptr)
		{
			RtlCopyMemory (ptr, text, size);
			GlobalUnlock (hmem);

			if (!SetClipboardData (CF_UNICODETEXT, hmem))
				GlobalFree (hmem);
		}
		else
		{
			GlobalFree (hmem);
		}
	}

	CloseClipboard ();
}

// "1.2.3.4:443" -> "1.2.3.4", "[::1]:53" -> "::1"
static VOID _dash_hostaddress (
	_In_ LPCWSTR remote,
	_Out_writes_ (length) LPWSTR buffer,
	_In_ ULONG length
)
{
	LPWSTR ptr;

	if (remote[0] == L'[')
	{
		_r_str_copy (buffer, length, remote + 1);

		ptr = wcschr (buffer, L']');

		if (ptr)
			*ptr = UNICODE_NULL;

		return;
	}

	_r_str_copy (buffer, length, remote);

	ptr = wcschr (buffer, L':');

	// a single colon is the port separator (bare ipv6 has many)
	if (ptr && !wcschr (ptr + 1, L':'))
		*ptr = UNICODE_NULL;
}

static VOID _dash_opendetail (
	_In_ ULONG_PTR app_hash
)
{
	if (!app_hash)
		return;

	dash_detail_hash = app_hash;
	dash_ui.scroll[NW_PAGE_APPDETAIL] = 0.0f;

	_dash_refreshsigner ();
	_dash_setpage (NW_PAGE_APPDETAIL);
}

static VOID _dash_togglerule (
	_In_ HWND hwnd,
	_In_ INT index
)
{
	HWND hmain = _r_app_gethwnd ();
	PITEM_RULE ptr_rule;
	PR_LIST rules;
	BOOLEAN new_val;
	WCHAR message[160];

	if (index < 0 || (ULONG)index >= dash_rules_count)
		return;

	ptr_rule = _app_getrulebyid (dash_rules_view[index].rule_idx);

	if (!ptr_rule)
		return;

	new_val = !ptr_rule->is_enabled;

	// switching off a block rule (or on an allow rule) lowers protection
	if ((ptr_rule->action == FWP_ACTION_BLOCK) != new_val && !_app_shields_verify (hwnd, L"Enter your password to change this rule."))
	{
		_r_obj_dereference (ptr_rule);
		return;
	}

	_app_ruleenable (ptr_rule, new_val, TRUE);

	_r_str_printf (message, RTL_NUMBER_OF (message), L"%s %s", ptr_rule->name ? ptr_rule->name->buffer : L"Rule", new_val ? L"is on" : L"is off");

	// the list takes over our reference
	rules = _r_obj_createlist_ex (2, &_r_obj_dereference);

	_r_obj_addlistitem (rules, ptr_rule);

	if (_wfp_isfiltersinstalled ())
		_wfp_create4filters (_wfp_getenginehandle (), rules, DBG_ARG, FALSE);

	_r_obj_dereference (rules);

	if (hmain)
	{
		_app_listview_updateitemby_param (hmain, dash_rules_view[index].rule_idx, FALSE);
		_app_profile_save (hmain);
	}

	dash_rules_view[index].is_enabled = new_val;

	_dash_refreshrules ();
	_app_dashboard_toast (message);
}

static VOID _dash_closeconnection (
	_In_ INT index
)
{
	PITEM_NETWORK ptr_network;
	MIB_TCPROW tcprow;
	ULONG_PTR net_hash;
	BOOLEAN is_closed = FALSE;

	if (index < 0 || (ULONG)index >= dash_conn_count)
		return;

	net_hash = dash_conn_view[index].net_hash;
	ptr_network = _app_network_getitem (net_hash);

	if (!ptr_network)
	{
		_dash_refreshconnections ();
		return;
	}

	if (ptr_network->af == AF_INET && ptr_network->state == MIB_TCP_STATE_ESTAB)
	{
		RtlZeroMemory (&tcprow, sizeof (tcprow));

		tcprow.dwState = MIB_TCP_STATE_DELETE_TCB;
		tcprow.dwLocalAddr = ptr_network->local_addr.S_un.S_addr;
		tcprow.dwLocalPort = _r_byteswap_ushort ((USHORT)ptr_network->local_port);
		tcprow.dwRemoteAddr = ptr_network->remote_addr.S_un.S_addr;
		tcprow.dwRemotePort = _r_byteswap_ushort ((USHORT)ptr_network->remote_port);

		if (SetTcpEntry (&tcprow) == NO_ERROR)
		{
			HWND hmain = _r_app_gethwnd ();

			INT item_id = hmain ? _app_listview_finditem (hmain, IDC_NETWORK, net_hash) : -1;

			if (item_id != -1)
				_r_listview_deleteitem (hmain, IDC_NETWORK, item_id);

			_app_network_removeitem (net_hash);

			is_closed = TRUE;
		}
	}

	_r_obj_dereference (ptr_network);

	_dash_refreshconnections ();

	_app_dashboard_toast (is_closed ? L"Connection closed" : L"This connection could not be closed");
}

static VOID _dash_setblocklist (
	_In_ HWND hwnd,
	_In_ INT index
)
{
	static const INT first_ids[] = {IDM_BLOCKLIST_SPY_DISABLE, IDM_BLOCKLIST_UPDATE_DISABLE, IDM_BLOCKLIST_EXTRA_DISABLE};
	static LPCWSTR keys[] = {L"BlocklistSpyState", L"BlocklistUpdateState", L"BlocklistExtraState"};
	static const LONG defaults[] = {2, 0, 0};

	HWND hmain = _r_app_gethwnd ();
	INT list = index / 3;
	INT state = index % 3;

	if (index < 0 || list > 2 || !hmain)
		return;

	if (_r_calc_clamp (_r_config_getlong (keys[list], defaults[list]), 0, 2) == state)
		return;

	// anything but "block" weakens protection
	if (state != 2 && !_app_shields_verify (hwnd, L"Enter your password to change the blocklist."))
		return;

	SendMessageW (hmain, WM_COMMAND, MAKEWPARAM (first_ids[list] + state, 0), 0);

	_dash_refreshshields ();
	_app_dashboard_toast (L"Blocklist updated");
}

static VOID _dash_addapp (
	_In_ HWND hwnd
)
{
	static COMDLG_FILTERSPEC filters[] = {
		L"Programs (*.exe)", L"*.exe",
		L"All files (*.*)", L"*.*",
	};

	HWND hmain = _r_app_gethwnd ();
	R_FILE_DIALOG file_dialog;
	PR_STRING path;
	ULONG_PTR app_hash = 0;

	if (!hmain)
		return;

	if (FAILED (_r_filedialog_initialize (&file_dialog, PR_FILEDIALOG_OPENFILE)))
		return;

	_r_filedialog_setfilter (&file_dialog, filters, RTL_NUMBER_OF (filters));

	if (SUCCEEDED (_r_filedialog_show (hwnd, &file_dialog)))
	{
		if (SUCCEEDED (_r_filedialog_getpath (&file_dialog, &path)))
		{
			app_hash = _app_addapplication (hmain, DATA_UNKNOWN, path, NULL, NULL);

			if (app_hash)
			{
				_app_listview_updateby_param (hmain, app_hash, PR_SETITEM_UPDATE, TRUE);
				_app_profile_save (hmain);
			}

			_r_obj_dereference (path);
		}
	}

	_r_filedialog_destroy (&file_dialog);

	if (app_hash)
	{
		_dash_refreshapps ();
		_dash_opendetail (app_hash);

		_app_dashboard_toast (L"Program added. It stays blocked until you allow it.");
	}
}

static VOID _dash_removeapp (
	_In_ HWND hwnd
)
{
	HWND hmain = _r_app_gethwnd ();
	PITEM_APP ptr_app;
	PR_ARRAY guids;
	PR_STRING name;
	WCHAR question[256];
	ULONG_PTR app_hash = dash_detail_hash;
	ENUM_TYPE_DATA type;

	if (!app_hash || !hmain)
		return;

	ptr_app = _app_getappitem (app_hash);

	if (!ptr_app)
		return;

	if (ptr_app->is_undeletable)
	{
		_r_obj_dereference (ptr_app);
		_app_dashboard_toast (L"Windows needs this program, it cannot be removed");

		return;
	}

	name = _app_getappdisplayname (ptr_app, TRUE);

	_r_str_printf (question, RTL_NUMBER_OF (question), L"Remove %s from NapWall?\r\n\r\nIts rules are deleted. If it tries to connect again you will get a new alert.", name ? name->buffer : L"this program");

	if (name)
		_r_obj_dereference (name);

	if (_r_show_message (hwnd, MB_YESNO | MB_ICONEXCLAMATION, NULL, question) != IDYES || !_app_shields_verify (hwnd, L"Enter your password to remove this program."))
	{
		_r_obj_dereference (ptr_app);
		return;
	}

	guids = _r_obj_createarray (sizeof (GUID), NULL);

	if (!_r_obj_isempty (ptr_app->guids))
		_r_obj_addarrayitems (guids, ptr_app->guids->items, ptr_app->guids->count);

	type = ptr_app->type;

	_app_listview_removeitem (hmain, app_hash, type);

	_app_timer_reset (hmain, ptr_app);
	_app_notify_freeobject (NULL, ptr_app);

	_r_obj_dereference (ptr_app);

	_r_queuedlock_acquireexclusive (&lock_apps);
	_app_freeapplication (hmain, app_hash);
	_r_queuedlock_releaseexclusive (&lock_apps);

	if (!_r_obj_isempty (guids) && _wfp_isfiltersinstalled ())
		_wfp_destroyfilters_array (_wfp_getenginehandle (), guids, DBG_ARG);

	_r_obj_dereference (guids);

	_app_profile_save (hmain);

	dash_detail_hash = 0;

	_dash_refreshapps ();
	_dash_setpage (NW_PAGE_APPS);

	_app_dashboard_toast (L"Program removed");
}

static VOID _dash_openfolder ()
{
	PITEM_APP ptr_app;
	HRESULT status = E_FAIL;

	if (!dash_detail_hash)
		return;

	ptr_app = _app_getappitem (dash_detail_hash);

	if (!ptr_app)
		return;

	if (ptr_app->real_path && _app_isappvalidpath (ptr_app->real_path))
		status = _r_shell_showfile (&ptr_app->real_path->sr);

	_r_obj_dereference (ptr_app);

	if (FAILED (status))
		_app_dashboard_toast (L"This program has no folder on disk");
}


//
// Rule editor
//

static VOID _dash_edit_filter ()
{
	LPCWSTR query = dash_edit.fields[NW_RE_FIELD_SEARCH];
	ULONG count = 0;
	ULONG checked = 0;

	for (ULONG i = 0; i < dash_edit_all_count; i++)
	{
		if (dash_edit_all[i].is_checked)
			checked += 1;

		if (query[0] && !_dash_containsi (dash_edit_all[i].name, query))
			continue;

		dash_edit_view[count] = dash_edit_all[i];
		dash_edit_view_index[count] = i;

		count += 1;
	}

	dash_edit.apps = dash_edit_view;
	dash_edit.app_count = count;
	dash_edit.checked_count = checked;
}

static INT _dash_edit_protoindex (
	_In_ UINT8 protocol
)
{
	switch (protocol)
	{
		case 0:
			return 0;

		case IPPROTO_TCP:
			return 1;

		case IPPROTO_UDP:
			return 2;

		case IPPROTO_ICMP:
		case IPPROTO_ICMPV6:
			return 3;
	}

	return -1;
}

static VOID _dash_edit_open (
	_In_opt_ PITEM_RULE ptr_rule,
	_In_ ULONG_PTR rule_idx,
	_In_opt_ LPCWSTR name,
	_In_opt_ LPCWSTR remote,
	_In_ ULONG_PTR app_hash,
	_In_ FWP_DIRECTION direction,
	_In_ UINT8 protocol,
	_In_ ADDRESS_FAMILY af,
	_In_ INT return_page
)
{
	PITEM_APP ptr_app;
	PR_STRING app_name;
	ULONG count = 0;

	RtlZeroMemory (&dash_edit, sizeof (dash_edit));

	dash_edit.error_field = -1;
	dash_edit_rule_idx = rule_idx;
	dash_edit_return = return_page;

	if (ptr_rule)
	{
		_r_str_copy (dash_edit.fields[NW_RE_FIELD_NAME], NW_RE_FIELD_CCH, ptr_rule->name ? ptr_rule->name->buffer : L"");
		_r_str_copy (dash_edit.fields[NW_RE_FIELD_REMOTE], NW_RE_FIELD_CCH, ptr_rule->rule_remote ? ptr_rule->rule_remote->buffer : L"");
		_r_str_copy (dash_edit.fields[NW_RE_FIELD_LOCAL], NW_RE_FIELD_CCH, ptr_rule->rule_local ? ptr_rule->rule_local->buffer : L"");

		direction = ptr_rule->direction;
		protocol = ptr_rule->protocol;
		af = ptr_rule->af;

		dash_edit.is_block = (ptr_rule->action == FWP_ACTION_BLOCK);
		dash_edit.is_enabled = (ptr_rule->is_enabled != 0);
		dash_edit.is_readonly = !_dash_isuserrule (ptr_rule);
	}
	else
	{
		dash_edit.is_new = TRUE;
		dash_edit.is_enabled = TRUE;

		if (name)
			_r_str_copy (dash_edit.fields[NW_RE_FIELD_NAME], NW_RE_FIELD_CCH, name);

		if (remote)
			_r_str_copy (dash_edit.fields[NW_RE_FIELD_REMOTE], NW_RE_FIELD_CCH, remote);
	}

	dash_edit.direction = (direction == FWP_DIRECTION_INBOUND) ? 1 : ((direction == FWP_DIRECTION_MAX) ? 2 : 0);
	dash_edit.protocol = _dash_edit_protoindex (protocol);
	dash_edit_proto_raw = protocol;
	dash_edit_af = af;

	// every known program, the rule's own ones ticked
	_dash_refreshapps ();

	for (ULONG i = 0; dash_apps_all && i < dash_apps_all_count && count < DASH_EDIT_APPS_MAX; i++)
	{
		PDASH_EDIT_APP item = &dash_edit_all[count++];

		_r_str_copy (item->name, RTL_NUMBER_OF (item->name), dash_apps_all[i].name);

		item->app_hash = dash_apps_all[i].app_hash;
		item->is_checked = ptr_rule ? (ptr_rule->apps && _r_obj_findhashtable (ptr_rule->apps, item->app_hash)) : (app_hash && item->app_hash == app_hash);
	}

	dash_edit_all_count = count;

	// a program that is not listed yet (rare) still gets its name shown
	if (app_hash && !ptr_rule && !dash_edit.fields[NW_RE_FIELD_NAME][0])
	{
		ptr_app = _app_getappitem (app_hash);

		if (ptr_app)
		{
			app_name = _app_getappdisplayname (ptr_app, TRUE);

			if (app_name)
			{
				_r_str_printf (dash_edit.fields[NW_RE_FIELD_NAME], NW_RE_FIELD_CCH, L"%s rule", app_name->buffer);
				_r_obj_dereference (app_name);
			}

			_r_obj_dereference (ptr_app);
		}
	}

	_dash_edit_filter ();

	dash_ui.scroll[NW_PAGE_RULEEDIT] = 0.0f;
	dash_ui.edit_focus = dash_edit.is_readonly ? -1 : (dash_edit.fields[NW_RE_FIELD_NAME][0] ? NW_RE_FIELD_REMOTE : NW_RE_FIELD_NAME);

	_dash_setpage (NW_PAGE_RULEEDIT);
	dash_ui.edit_focus = dash_edit.is_readonly ? -1 : (dash_edit.fields[NW_RE_FIELD_NAME][0] ? NW_RE_FIELD_REMOTE : NW_RE_FIELD_NAME);
}

static VOID _dash_edit_openrow (
	_In_ INT index
)
{
	PITEM_RULE ptr_rule;

	if (index < 0 || (ULONG)index >= dash_rules_count)
		return;

	ptr_rule = _app_getrulebyid (dash_rules_view[index].rule_idx);

	if (!ptr_rule)
		return;

	_dash_edit_open (ptr_rule, dash_rules_view[index].rule_idx, NULL, NULL, 0, FWP_DIRECTION_OUTBOUND, 0, AF_UNSPEC, NW_PAGE_RULES);

	_r_obj_dereference (ptr_rule);
}

static VOID _dash_edit_close ()
{
	dash_ui.edit_focus = -1;

	_dash_setpage (dash_edit_return == NW_PAGE_APPDETAIL && dash_detail_hash ? NW_PAGE_APPDETAIL : NW_PAGE_RULES);
}

static VOID _dash_edit_seterror (
	_In_ INT field,
	_In_ LPCWSTR text
)
{
	dash_edit.error_field = field;

	_r_str_copy (dash_edit.error, RTL_NUMBER_OF (dash_edit.error), text);

	if (field >= 0)
		dash_ui.edit_focus = field;
}

// "a, b c;d" -> "a;b;c;d" and checks every part; FALSE on the first bad one
static BOOLEAN _dash_edit_normalize (
	_In_ INT field,
	_Out_ PR_STRING *out
)
{
	WCHAR buffer[NW_RE_FIELD_CCH];
	WCHAR message[128];
	R_STRINGREF remaining_part;
	R_STRINGREF first_part;
	ITEM_ADDRESS address;
	LPCWSTR src = dash_edit.fields[field];
	SIZE_T length = 0;
	PR_STRING string;

	*out = NULL;

	for (SIZE_T i = 0; src[i] && length + 1 < RTL_NUMBER_OF (buffer); i++)
	{
		WCHAR ch = src[i];

		if (ch == L',' || ch == L' ' || ch == L'\t' || ch == L'\r' || ch == L'\n')
			ch = DIVIDER_RULE[0];

		// no empty parts
		if (ch == DIVIDER_RULE[0] && (length == 0 || buffer[length - 1] == DIVIDER_RULE[0]))
			continue;

		buffer[length++] = ch;
	}

	while (length && buffer[length - 1] == DIVIDER_RULE[0])
		length -= 1;

	buffer[length] = UNICODE_NULL;

	if (!length)
		return TRUE; // empty = any address

	if (length > RULE_RULE_CCH_MAX)
	{
		_dash_edit_seterror (field, L"Too many addresses for one rule. Split them into two rules.");
		return FALSE;
	}

	string = _r_obj_createstring (buffer);

	_r_obj_initializestringref2 (&remaining_part, &string->sr);

	while (remaining_part.length != 0)
	{
		_r_str_splitatchar (&remaining_part, DIVIDER_RULE[0], &first_part, &remaining_part);

		if (!_app_parserulestring (&first_part, &address))
		{
			WCHAR part[96];

			_r_str_copystring (part, RTL_NUMBER_OF (part), &first_part);
			_r_str_printf (message, RTL_NUMBER_OF (message), L"\x201C%s\x201D is not an address, range, port or host name.", part);

			_dash_edit_seterror (field, message);

			_r_obj_dereference (string);

			return FALSE;
		}
	}

	// keep the cleaned text in the field
	_r_str_copy (dash_edit.fields[field], NW_RE_FIELD_CCH, buffer);

	*out = string;

	return TRUE;
}

static VOID _dash_edit_save (
	_In_ HWND hwnd
)
{
	static const UINT8 protos[] = {0, IPPROTO_TCP, IPPROTO_UDP, IPPROTO_ICMP};
	static const FWP_DIRECTION dirs[] = {FWP_DIRECTION_OUTBOUND, FWP_DIRECTION_INBOUND, FWP_DIRECTION_MAX};

	HWND hmain = _r_app_gethwnd ();
	PR_STRING name = NULL;
	PR_STRING remote = NULL;
	PR_STRING local = NULL;
	PITEM_RULE ptr_rule;
	PR_LIST rules;
	ULONG_PTR rule_idx = dash_edit_rule_idx;
	FWP_ACTION_TYPE action;
	FWP_DIRECTION direction;
	UINT8 protocol;
	WCHAR message[160];
	BOOLEAN is_weaker;

	if (!hmain)
		return;

	dash_edit.error_field = -1;
	dash_edit.error[0] = UNICODE_NULL;

	action = dash_edit.is_block ? FWP_ACTION_BLOCK : FWP_ACTION_PERMIT;
	direction = dirs[max (0, min (2, dash_edit.direction))];

	if (dash_edit.protocol < 0)
		protocol = dash_edit_proto_raw;
	else if (dash_edit.protocol == 3 && dash_edit_af == AF_INET6)
		protocol = IPPROTO_ICMPV6;
	else
		protocol = protos[dash_edit.protocol];

	if (!dash_edit.is_readonly)
	{
		name = _r_obj_createstring (dash_edit.fields[NW_RE_FIELD_NAME]);

		_r_str_trimstring2 (&name->sr, DIVIDER_TRIM DIVIDER_RULE, 0);

		if (_r_obj_isstringempty2 (name))
		{
			_r_obj_dereference (name);
			_dash_edit_seterror (NW_RE_FIELD_NAME, L"Give the rule a name.");

			return;
		}

		if (_r_str_getlength2 (&name->sr) > RULE_NAME_CCH_MAX)
			_r_obj_setstringlength (&name->sr, RULE_NAME_CCH_MAX * sizeof (WCHAR));

		if (!_dash_edit_normalize (NW_RE_FIELD_REMOTE, &remote) || !_dash_edit_normalize (NW_RE_FIELD_LOCAL, &local))
		{
			_r_obj_dereference (name);

			if (remote)
				_r_obj_dereference (remote);

			return;
		}
	}

	// an enabled allow rule, or switching off / weakening a block rule, needs the password
	is_weaker = (dash_edit.is_enabled && action == FWP_ACTION_PERMIT);

	if (!dash_edit.is_new)
	{
		ptr_rule = _app_getrulebyid (rule_idx);

		if (ptr_rule)
		{
			if (ptr_rule->action == FWP_ACTION_BLOCK && ptr_rule->is_enabled && (!dash_edit.is_enabled || action != FWP_ACTION_BLOCK))
				is_weaker = TRUE;

			_r_obj_dereference (ptr_rule);
		}
	}

	if (is_weaker && !_app_shields_verify (hwnd, L"Enter your password to save this rule."))
	{
		if (name)
			_r_obj_dereference (name);

		if (remote)
			_r_obj_dereference (remote);

		if (local)
			_r_obj_dereference (local);

		return;
	}

	if (dash_edit.is_new)
	{
		ptr_rule = _app_addrule (name, remote, local, direction, action, protocol, dash_edit_af);

		for (ULONG i = 0; i < dash_edit_all_count; i++)
		{
			if (dash_edit_all[i].is_checked && _app_isappfound (dash_edit_all[i].app_hash))
				_r_obj_addhashtableitem (ptr_rule->apps, dash_edit_all[i].app_hash, NULL);
		}

		_app_ruleenable (ptr_rule, dash_edit.is_enabled, TRUE);

		_r_queuedlock_acquireexclusive (&lock_rules);
		_r_obj_addlistitem_ex (rules_list, _r_obj_reference (ptr_rule), &rule_idx);
		_r_queuedlock_releaseexclusive (&lock_rules);

		if (rule_idx != SIZE_MAX)
			_app_listview_addruleitem (hmain, ptr_rule, rule_idx, TRUE);
	}
	else
	{
		ptr_rule = _app_getrulebyid (rule_idx);

		if (!ptr_rule)
		{
			if (name)
				_r_obj_dereference (name);

			if (remote)
				_r_obj_dereference (remote);

			if (local)
				_r_obj_dereference (local);

			_dash_edit_seterror (-1, L"This rule was removed in the meantime.");

			return;
		}

		ptr_rule->is_haveerrors = FALSE;

		if (!ptr_rule->is_readonly)
		{
			_r_obj_movereference (&ptr_rule->name, name);
			_r_obj_movereference (&ptr_rule->rule_remote, remote);
			_r_obj_movereference (&ptr_rule->rule_local, local);

			name = remote = local = NULL;

			ptr_rule->protocol = protocol;
			ptr_rule->direction = direction;
			ptr_rule->action = action;

			_r_obj_movereference (&ptr_rule->protocol_str, _app_db_getprotoname (protocol, ptr_rule->af, FALSE));

			if (ptr_rule->type == DATA_RULE_USER)
				ptr_rule->weight = (action == FWP_ACTION_BLOCK) ? FW_WEIGHT_RULE_USER_BLOCK : FW_WEIGHT_RULE_USER;
		}

		if (ptr_rule->type == DATA_RULE_USER && !dash_edit.is_readonly)
		{
			_r_obj_clearhashtable (ptr_rule->apps);

			for (ULONG i = 0; i < dash_edit_all_count; i++)
			{
				if (!dash_edit_all[i].is_checked)
					continue;

				if (ptr_rule->is_forservices && _app_issystemhash (dash_edit_all[i].app_hash))
					continue;

				if (_app_isappfound (dash_edit_all[i].app_hash))
					_r_obj_addhashtableitem (ptr_rule->apps, dash_edit_all[i].app_hash, NULL);
			}
		}

		_app_ruleenable (ptr_rule, dash_edit.is_enabled, TRUE);

		_app_listview_updateitemby_param (hmain, rule_idx, FALSE);
	}

	if (name)
		_r_obj_dereference (name);

	if (remote)
		_r_obj_dereference (remote);

	if (local)
		_r_obj_dereference (local);

	_r_str_printf (message, RTL_NUMBER_OF (message), L"%s %s", ptr_rule->name ? ptr_rule->name->buffer : L"Rule", dash_edit.is_new ? L"created" : L"saved");

	// apply (the list takes over our reference)
	rules = _r_obj_createlist_ex (2, &_r_obj_dereference);

	_r_obj_addlistitem (rules, ptr_rule);

	if (_wfp_isfiltersinstalled ())
		_wfp_create4filters (_wfp_getenginehandle (), rules, DBG_ARG, FALSE);

	_r_obj_dereference (rules);

	_app_listview_updateby_id (hmain, DATA_LISTVIEW_CURRENT, PR_UPDATE_TYPE);
	_app_profile_save (hmain);

	if (dash_edit.is_new)
		dash_ui.rules_tab = 0;

	_dash_refreshrules ();
	_dash_edit_close ();

	_app_dashboard_toast (message);
}

static VOID _dash_edit_delete (
	_In_ HWND hwnd
)
{
	HWND hmain = _r_app_gethwnd ();
	PR_HASHTABLE apps_checker;
	PR_ARRAY guids;
	PITEM_RULE ptr_rule;
	ULONG_PTR rule_idx = dash_edit_rule_idx;
	ULONG_PTR hash_code;
	ULONG_PTR enum_key = 0;
	WCHAR question[200];

	if (dash_edit.is_new || dash_edit.is_readonly || !hmain)
		return;

	ptr_rule = _app_getrulebyid (rule_idx);

	if (!ptr_rule)
	{
		_dash_edit_close ();
		return;
	}

	_r_str_printf (question, RTL_NUMBER_OF (question), L"Delete the rule \x201C%s\x201D?", ptr_rule->name ? ptr_rule->name->buffer : L"");

	if (_r_show_message (hwnd, MB_YESNO | MB_ICONEXCLAMATION, NULL, question) != IDYES)
	{
		_r_obj_dereference (ptr_rule);
		return;
	}

	if (ptr_rule->action == FWP_ACTION_BLOCK && ptr_rule->is_enabled && !_app_shields_verify (hwnd, L"Enter your password to delete this rule."))
	{
		_r_obj_dereference (ptr_rule);
		return;
	}

	guids = _r_obj_createarray (sizeof (GUID), NULL);
	apps_checker = _r_obj_createhashtable (sizeof (SHORT), NULL);

	if (!_r_obj_isempty (ptr_rule->guids))
		_r_obj_addarrayitems (guids, ptr_rule->guids->items, ptr_rule->guids->count);

	while (_r_obj_enumhashtable (ptr_rule->apps, NULL, &hash_code, &enum_key))
		_r_obj_addhashtableitem (apps_checker, hash_code, NULL);

	_app_listview_removeitem (hmain, rule_idx, ptr_rule->type);

	_r_obj_reference (ptr_rule); // same as the classic delete: the list drops its own reference

	_r_queuedlock_acquireexclusive (&lock_rules);
	_r_obj_setlistitem (rules_list, rule_idx, NULL);
	_r_queuedlock_releaseexclusive (&lock_rules);

	enum_key = 0;

	while (_r_obj_enumhashtable (apps_checker, NULL, &hash_code, &enum_key))
		_app_listview_updateitemby_param (hmain, hash_code, TRUE);

	if (!_r_obj_isempty (guids) && _wfp_isfiltersinstalled ())
		_wfp_destroyfilters_array (_wfp_getenginehandle (), guids, DBG_ARG);

	_r_obj_dereference (guids);
	_r_obj_dereference (apps_checker);
	_r_obj_dereference (ptr_rule);

	_app_profile_save (hmain);

	_dash_refreshrules ();
	_dash_edit_close ();

	_app_dashboard_toast (L"Rule deleted");
}

static VOID _dash_edit_type (
	_In_ WCHAR ch
)
{
	INT field = dash_ui.edit_focus;
	LPWSTR text;
	SIZE_T length;

	if (field < 0 || field >= NW_RE_FIELD_COUNT || dash_edit.is_readonly)
		return;

	text = dash_edit.fields[field];
	length = wcslen (text);

	if (ch == VK_BACK)
	{
		if (length)
			text[length - 1] = UNICODE_NULL;
	}
	else if (length + 1 < NW_RE_FIELD_CCH)
	{
		text[length] = ch;
		text[length + 1] = UNICODE_NULL;
	}

	if (dash_edit.error_field == field)
	{
		dash_edit.error_field = -1;
		dash_edit.error[0] = UNICODE_NULL;
	}

	if (field == NW_RE_FIELD_SEARCH)
	{
		dash_ui.scroll[NW_PAGE_RULEEDIT] = 0.0f;
		_dash_edit_filter ();
	}
}

static VOID _dash_edit_paste (
	_In_ HWND hwnd
)
{
	HANDLE hdata;
	LPCWSTR text;

	if (dash_ui.edit_focus < 0 || !OpenClipboard (hwnd))
		return;

	hdata = GetClipboardData (CF_UNICODETEXT);

	if (hdata)
	{
		text = GlobalLock (hdata);

		if (text)
		{
			for (SIZE_T i = 0; text[i]; i++)
			{
				WCHAR ch = text[i];

				if (ch == L'\r' || ch == L'\n' || ch == L'\t')
					ch = L' ';

				if (ch >= 0x20)
					_dash_edit_type (ch);
			}

			GlobalUnlock (hdata);
		}
	}

	CloseClipboard ();
}

static VOID _dash_edit_click (
	_In_ HWND hwnd,
	_In_ INT kind,
	_In_ INT index
)
{
	BOOLEAN is_editable = !dash_edit.is_readonly;

	switch (kind)
	{
		case NW_HIT_RE_FIELD:
		{
			if (index >= 0 && index < NW_RE_FIELD_COUNT && is_editable)
				dash_ui.edit_focus = index;

			return;
		}

		case NW_HIT_RE_PROTO:
		{
			if (is_editable && index >= 0 && index <= 3)
				dash_edit.protocol = index;

			break;
		}

		case NW_HIT_RE_DIR:
		{
			if (is_editable && index >= 0 && index <= 2)
				dash_edit.direction = index;

			break;
		}

		case NW_HIT_RE_ACTION:
		{
			if (is_editable && (index == 0 || index == 1))
				dash_edit.is_block = (index == 1);

			break;
		}

		case NW_HIT_RE_ENABLE:
		{
			dash_edit.is_enabled = !dash_edit.is_enabled;
			break;
		}

		case NW_HIT_RE_APP:
		{
			if (is_editable && index >= 0 && (ULONG)index < dash_edit.app_count)
			{
				PDASH_EDIT_APP item = &dash_edit_all[dash_edit_view_index[index]];

				item->is_checked = !item->is_checked;

				_dash_edit_filter ();
			}

			break;
		}

		case NW_HIT_RE_ALLAPPS:
		{
			if (is_editable)
			{
				for (ULONG i = 0; i < dash_edit_all_count; i++)
					dash_edit_all[i].is_checked = FALSE;

				_dash_edit_filter ();
			}

			break;
		}

		case NW_HIT_RE_SAVE:
		{
			_dash_edit_save (hwnd);
			break;
		}

		case NW_HIT_RE_CANCEL:
		{
			_dash_edit_close ();
			break;
		}

		case NW_HIT_RE_DELETE:
		{
			_dash_edit_delete (hwnd);
			break;
		}
	}

	// a failed save points the caret at the bad field; ticking programs keeps the search typing
	if (kind != NW_HIT_RE_SAVE && !(kind == NW_HIT_RE_APP && dash_ui.edit_focus == NW_RE_FIELD_SEARCH))
		dash_ui.edit_focus = -1;
}
static VOID _dash_setpalette (
	_In_ BOOLEAN is_open
)
{
	dash_ui.is_palette = is_open;
	dash_ui.palette_query[0] = UNICODE_NULL;
	dash_ui.palette_sel = 0;
	dash_ui.is_searchfocus = FALSE;
}

static VOID _dash_runpalette (
	_In_ HWND hwnd,
	_In_ INT index
)
{
	DASH_PALETTE_TARGET target;

	if (index < 0 || (ULONG)index >= dash_palette_count)
		return;

	target = dash_palette_targets[index];

	_dash_setpalette (FALSE);

	switch (target.kind)
	{
		case DASH_PAL_TARGET_APP:
		{
			_dash_toggleapp (hwnd, target.value);
			break;
		}

		case DASH_PAL_TARGET_SHIELD:
		{
			_app_shields_set (hwnd, (ULONG)target.value, !_app_shields_isenabled ((ULONG)target.value));
			_dash_refreshshields ();

			break;
		}

		case DASH_PAL_TARGET_PAGE:
		{
			_dash_setpage ((INT)target.value);
			break;
		}
	}
}

static VOID _dash_finishonboarding (
	_In_ HWND hwnd,
	_In_ BOOLEAN is_apply
)
{
	// core, panic, stealth, boot, lateral, dns, telemetry, watchdog, lock
	static const BOOLEAN levels[3][NW_SHIELD_COUNT] = {
		{TRUE, FALSE, TRUE, FALSE, TRUE, FALSE, FALSE, TRUE, FALSE},
		{TRUE, FALSE, TRUE, TRUE, TRUE, FALSE, TRUE, TRUE, FALSE},
		{TRUE, FALSE, TRUE, TRUE, TRUE, TRUE, TRUE, TRUE, TRUE},
	};

	static LPCWSTR names[] = {L"Relaxed", L"Balanced", L"Fortress"};

	INT level = dash_ui.onboard_level;
	WCHAR message[96];

	if (level < 0 || level > 2)
		level = 1;

	dash_ui.is_onboarding = FALSE;

	_r_config_setboolean (DASH_CONFIG_ONBOARDED, TRUE);

	if (!is_apply)
		return;

	// switch things on first, then off (setup never removes a password)
	for (INT pass = 0; pass < 2; pass++)
	{
		for (ULONG id = 0; id < NW_SHIELD_COUNT; id++)
		{
			BOOLEAN want = levels[level][id];

			if (id == NW_SHIELD_PANIC || (id == NW_SHIELD_LOCK && !want))
				continue;

			if (want != (pass == 0))
				continue;

			if (_app_shields_isenabled (id) != want)
				_app_shields_set (hwnd, id, want);
		}
	}

	_dash_refreshshields ();

	_r_str_printf (message, RTL_NUMBER_OF (message), L"Protection level set to %s", names[level]);
	_app_dashboard_toast (message);
}

static VOID _dash_togglesetting (
	_In_ HWND hwnd,
	_In_ INT index
)
{
	HWND hmain = _r_app_gethwnd ();
	INT command = 0;

	switch (index)
	{
		case NW_SET_LOCK:
		{
			_app_shields_set (hwnd, NW_SHIELD_LOCK, !_app_shields_isenabled (NW_SHIELD_LOCK));
			_dash_refreshshields ();

			return;
		}

		case NW_SET_NOTIFY:
		{
			command = IDM_TRAY_ENABLENOTIFICATIONS_CHK;
			break;
		}

		case NW_SET_SOUND:
		{
			command = IDM_TRAY_ENABLENOTIFICATIONSSOUND_CHK;
			break;
		}

		case NW_SET_SILENT:
		{
			command = IDM_TRAY_NOTIFICATIONFULLSCREENSILENTMODE_CHK;
			break;
		}

		case NW_SET_TRAY:
		{
			command = IDM_TRAY_NOTIFICATIONONTRAY_CHK;
			break;
		}

		case NW_SET_AUTORUN:
		{
			command = IDM_LOADONSTARTUP_CHK;
			break;
		}

		case NW_SET_STARTMIN:
		{
			command = IDM_STARTMINIMIZED_CHK;
			break;
		}

		case NW_SET_LOG:
		{
			command = IDM_TRAY_ENABLELOG_CHK;
			break;
		}
	}

	// the main window keeps its toolbar and menus in sync
	if (command && hmain)
		SendMessageW (hmain, WM_COMMAND, MAKEWPARAM (command, 0), 0);
}

static VOID _dash_onaction (
	_In_ HWND hwnd,
	_In_ INT index
)
{
	switch (index)
	{
		case NW_ACT_COPY_HOST:
		{
			WCHAR address[80];
			WCHAR message[128];

			if (dash_net_selected < 0 || (ULONG)dash_net_selected >= dash_net_host_count)
				break;

			_dash_hostaddress (dash_net_hosts[dash_net_selected].remote, address, RTL_NUMBER_OF (address));
			_dash_copytext (hwnd, address);

			_r_str_printf (message, RTL_NUMBER_OF (message), L"Copied %s", address);
			_app_dashboard_toast (message);

			break;
		}

		case NW_ACT_HOST_APP:
		{
			if (dash_net_selected < 0 || (ULONG)dash_net_selected >= dash_net_host_count || !dash_apps_all)
				break;

			for (ULONG i = 0; i < dash_apps_all_count; i++)
			{
				if (_wcsicmp (dash_apps_all[i].name, dash_net_hosts[dash_net_selected].app) == 0)
				{
					_dash_opendetail (dash_apps_all[i].app_hash);
					return;
				}
			}

			_app_dashboard_toast (L"This program is not in the applications list");

			break;
		}

		case NW_ACT_ONBOARD_CONTINUE:
		case NW_ACT_ONBOARD_SKIP:
		{
			_dash_finishonboarding (hwnd, index == NW_ACT_ONBOARD_CONTINUE);
			break;
		}

		case NW_ACT_CHANGE_PASSWORD:
		{
			_app_shields_changepassword (hwnd);
			_dash_refreshshields ();

			break;
		}

		case NW_ACT_ADD_APP:
		{
			_dash_addapp (hwnd);
			break;
		}

		case NW_ACT_REMOVE_APP:
		{
			_dash_removeapp (hwnd);
			break;
		}

		case NW_ACT_OPEN_FOLDER:
		{
			_dash_openfolder ();
			break;
		}

		case NW_ACT_RUN_SETUP:
		{
			dash_ui.is_onboarding = TRUE;
			dash_ui.onboard_level = 1;

			break;
		}

		case NW_ACT_PALETTE:
		{
			_dash_setpalette (TRUE);
			break;
		}

		case NW_ACT_NEW_RULE:
		{
			_dash_edit_open (NULL, SIZE_MAX, NULL, NULL, 0, FWP_DIRECTION_OUTBOUND, 0, AF_UNSPEC, NW_PAGE_RULES);
			break;
		}

		case NW_ACT_APP_RULE:
		{
			if (dash_detail_hash)
				_dash_edit_open (NULL, SIZE_MAX, NULL, NULL, dash_detail_hash, FWP_DIRECTION_OUTBOUND, 0, AF_UNSPEC, NW_PAGE_APPDETAIL);

			break;
		}
	}
}

static VOID _dash_onclick (
	_In_ HWND hwnd,
	_In_ INT kind,
	_In_ INT index
)
{
	HWND hmain = _r_app_gethwnd ();
	BOOLEAN is_searchclick = (kind == NW_HIT_SEARCH);

	if (kind >= NW_HIT_RE_FIELD && kind <= NW_HIT_RE_ALLAPPS)
	{
		_dash_edit_click (hwnd, kind, index);

		if (IsWindow (hwnd))
			InvalidateRect (hwnd, NULL, FALSE);

		return;
	}

	if (dash_ui.page == NW_PAGE_RULEEDIT)
		dash_ui.edit_focus = -1;

	switch (kind)
	{
		case NW_HIT_RULE_ROW:
		{
			_dash_edit_openrow (index);
			break;
		}

		case NW_HIT_APP_ROW:
		{
			if (index >= 0 && (ULONG)index < dash_apps_view_count && dash_apps_view)
				_dash_opendetail (dash_apps_view[index].app_hash);

			break;
		}

		case NW_HIT_DETAIL_ROW:
		{
			if (index >= 0 && (ULONG)index < dash_apps_view_count && dash_apps_view)
			{
				dash_detail_hash = dash_apps_view[index].app_hash;
				_dash_refreshsigner ();
			}

			break;
		}

		case NW_HIT_BACK:
		{
			_dash_setpage (NW_PAGE_APPS);
			break;
		}

		case NW_HIT_DETAIL_MODE:
		{
			PITEM_APP ptr_app = dash_detail_hash ? _app_getappitem (dash_detail_hash) : NULL;

			if (ptr_app)
			{
				BOOLEAN is_allowed = (ptr_app->is_enabled != 0);

				_r_obj_dereference (ptr_app);

				if (is_allowed != (index == 0))
					_dash_toggleapp (hwnd, dash_detail_hash);
			}

			break;
		}

		case NW_HIT_HOST:
		{
			if (index >= 0 && (ULONG)index < dash_net_host_count)
			{
				_r_str_copy (dash_net_sel_remote, RTL_NUMBER_OF (dash_net_sel_remote), dash_net_hosts[index].remote);
				_r_str_copy (dash_net_sel_app, RTL_NUMBER_OF (dash_net_sel_app), dash_net_hosts[index].app);
			}

			break;
		}

		case NW_HIT_ACTION:
		{
			_dash_onaction (hwnd, index);
			break;
		}

		case NW_HIT_PALETTE_ITEM:
		{
			_dash_runpalette (hwnd, index);
			break;
		}

		case NW_HIT_PALETTE_SHADE:
		{
			_dash_setpalette (FALSE);
			break;
		}

		case NW_HIT_LEVEL:
		{
			if (index >= 0 && index <= 2)
				dash_ui.onboard_level = index;

			break;
		}

		case NW_HIT_SETTING:
		{
			_dash_togglesetting (hwnd, index);
			break;
		}

		case NW_HIT_SECTION:
		{
			if (index >= NW_SECTION_GENERAL && index < NW_SECTION_COUNT)
				dash_ui.settings_section = index;

			break;
		}

		case NW_HIT_BLOCKLIST:
		{
			_dash_setblocklist (hwnd, index);
			break;
		}

		case NW_HIT_RULE_TAB:
		{
			if (index >= 0 && index <= 1 && dash_ui.rules_tab != index)
			{
				dash_ui.rules_tab = index;
				dash_ui.scroll[NW_PAGE_RULES] = 0.0f;

				_dash_refreshrules ();
			}

			break;
		}

		case NW_HIT_RULE_TOGGLE:
		{
			_dash_togglerule (hwnd, index);
			break;
		}

		case NW_HIT_CONN_CLOSE:
		{
			_dash_closeconnection (index);
			break;
		}

		case NW_HIT_CONN_ROW:
		{
			if (index >= 0 && (ULONG)index < dash_conn_count && dash_conn_view[index].app_hash)
				_dash_opendetail (dash_conn_view[index].app_hash);

			break;
		}

		case NW_HIT_MIN:
		{
			ShowWindow (hwnd, SW_MINIMIZE);
			break;
		}

		case NW_HIT_MAX:
		{
			ShowWindow (hwnd, IsZoomed (hwnd) ? SW_RESTORE : SW_MAXIMIZE);
			break;
		}

		case NW_HIT_CLOSE:
		{
			// keeps running in the tray
			DestroyWindow (hwnd);
			return;
		}

		case NW_HIT_NAV:
		{
			if (index < NW_PAGE_COUNT)
			{
				_dash_setpage (index);
			}
			else if (index == NW_NAV_EXIT)
			{
				if (hmain)
					PostMessageW (hmain, WM_COMMAND, MAKEWPARAM (IDM_EXIT, 0), 0);
			}

			break;
		}

		case NW_HIT_GOTO:
		case NW_HIT_STATUS:
		{
			_dash_setpage ((kind == NW_HIT_STATUS) ? NW_PAGE_SHIELDS : index);
			break;
		}

		case NW_HIT_PANIC:
		{
			_app_shields_set (hwnd, NW_SHIELD_PANIC, !_app_shields_isenabled (NW_SHIELD_PANIC));
			_dash_refreshshields ();

			break;
		}

		case NW_HIT_SHIELD:
		{
			if (index >= 0 && index < NW_SHIELD_COUNT)
			{
				_app_shields_set (hwnd, (ULONG)index, !_app_shields_isenabled ((ULONG)index));
				_dash_refreshshields ();
			}

			break;
		}

		case NW_HIT_APP_TOGGLE:
		{
			if (index >= 0 && (ULONG)index < dash_apps_view_count && dash_apps_view)
				_dash_toggleapp (hwnd, dash_apps_view[index].app_hash);

			break;
		}

		case NW_HIT_FILTER:
		{
			if (index >= 0 && index <= 2)
			{
				dash_ui.apps_filter = index;
				dash_ui.scroll[NW_PAGE_APPS] = 0.0f;

				_dash_buildview ();
			}

			break;
		}

		case NW_HIT_SEARCH:
		{
			dash_ui.is_searchfocus = TRUE;
			break;
		}
	}

	if (!is_searchclick && kind != NW_HIT_FILTER && kind != NW_HIT_APP_TOGGLE)
		dash_ui.is_searchfocus = FALSE;

	UNREFERENCED_PARAMETER (hmain);

	if (IsWindow (hwnd))
		InvalidateRect (hwnd, NULL, FALSE);
}

static VOID _dash_scroll (
	_In_ HWND hwnd,
	_In_ FLOAT delta
)
{
	INT page = dash_ui.page;
	FLOAT max_scroll = NwDash_GetScrollMax (page);
	FLOAT value = dash_ui.scroll[page] + delta;

	if (value > max_scroll)
		value = max_scroll;

	if (value < 0.0f)
		value = 0.0f;

	dash_ui.scroll[page] = value;

	InvalidateRect (hwnd, NULL, FALSE);
}

//
// Window
//

static FLOAT _dash_getanim ()
{
	return _dash_easeout ((FLOAT)(GetTickCount64 () - dash_anim_start) / DASH_ANIM_DURATION_MS);
}

static VOID _dash_applyframe (
	_In_ HWND hwnd
)
{
	BOOL is_dark = TRUE;
	COLORREF border = WND_BORDER_CLR;
	MARGINS margins = {0, 0, 0, 0};
	ULONG corner = 2; // DWMWCP_ROUND

	// win10 1809+ dark frame (attribute 20, older builds use 19)
	if (FAILED (DwmSetWindowAttribute (hwnd, 20, &is_dark, sizeof (is_dark))))
		DwmSetWindowAttribute (hwnd, 19, &is_dark, sizeof (is_dark));

	// win11: crimson hairline and rounded corners (fails silently on win10)
	DwmSetWindowAttribute (hwnd, 34, &border, sizeof (border)); // DWMWA_BORDER_COLOR
	DwmSetWindowAttribute (hwnd, 33, &corner, sizeof (corner)); // DWMWA_WINDOW_CORNER_PREFERENCE

	DwmExtendFrameIntoClientArea (hwnd, &margins);
}

static VOID _dash_paint (
	_In_ HWND hwnd
)
{
	DASH_SNAPSHOT snap;
	PAINTSTRUCT ps;
	RECT rect;
	HDC hdc;
	HDC hdc_buffer;
	HBITMAP hbitmap;
	HGDIOBJ old_bitmap;
	ULONG64 now;
	INT width;
	INT height;
	UINT dpi;

	hdc = BeginPaint (hwnd, &ps);

	if (!hdc)
		return;

	GetClientRect (hwnd, &rect);

	width = rect.right - rect.left;
	height = rect.bottom - rect.top;

	if (width > 0 && height > 0)
	{
		hdc_buffer = CreateCompatibleDC (hdc);
		hbitmap = CreateCompatibleBitmap (hdc, width, height);

		if (hdc_buffer && hbitmap)
		{
			old_bitmap = SelectObject (hdc_buffer, hbitmap);

			_dash_buildsnapshot (&snap);

			now = GetTickCount64 ();

			dash_ui.is_maximized = IsZoomed (hwnd);
			dash_ui.page_anim = _dash_easeout ((FLOAT)(now - dash_page_tick) / DASH_PAGE_ANIM_MS);

			// toast: fade in, hold, fade out
			if (dash_toast_tick && now - dash_toast_tick < DASH_TOAST_MS)
			{
				FLOAT t = (FLOAT)(now - dash_toast_tick);

				if (t < 200.0f)
					dash_ui.toast_alpha = t / 200.0f;
				else if (t > (FLOAT)DASH_TOAST_MS - 400.0f)
					dash_ui.toast_alpha = ((FLOAT)DASH_TOAST_MS - t) / 400.0f;
				else
					dash_ui.toast_alpha = 1.0f;
			}
			else
			{
				dash_ui.toast_alpha = 0.0f;
			}

			dpi = (UINT)_r_dc_getwindowdpi (hwnd);

			NwDash_Render (hdc_buffer, width, height, dpi, &snap, &dash_ui, _dash_getanim (), (FLOAT)(now - dash_open_tick) / 1000.0f);

			BitBlt (hdc, 0, 0, width, height, hdc_buffer, 0, 0, SRCCOPY);

			SelectObject (hdc_buffer, old_bitmap);
		}

		if (hbitmap)
			DeleteObject (hbitmap);

		if (hdc_buffer)
			DeleteDC (hdc_buffer);
	}

	EndPaint (hwnd, &ps);
}

static LRESULT _dash_nchittest (
	_In_ HWND hwnd,
	_In_ LPARAM lparam
)
{
	POINT pt = {GET_X_LPARAM (lparam), GET_Y_LPARAM (lparam)};
	RECT rect;
	LONG border;
	INT index;
	INT kind;

	ScreenToClient (hwnd, &pt);
	GetClientRect (hwnd, &rect);

	if (!IsZoomed (hwnd))
	{
		border = _r_dc_getdpi (6, _r_dc_getwindowdpi (hwnd));

		BOOLEAN is_left = pt.x < border;
		BOOLEAN is_right = pt.x >= rect.right - border;
		BOOLEAN is_top = pt.y < border;
		BOOLEAN is_bottom = pt.y >= rect.bottom - border;

		if (is_top && is_left)
			return HTTOPLEFT;

		if (is_top && is_right)
			return HTTOPRIGHT;

		if (is_bottom && is_left)
			return HTBOTTOMLEFT;

		if (is_bottom && is_right)
			return HTBOTTOMRIGHT;

		if (is_left)
			return HTLEFT;

		if (is_right)
			return HTRIGHT;

		if (is_top)
			return HTTOP;

		if (is_bottom)
			return HTBOTTOM;
	}

	kind = NwDash_HitTest (pt.x, pt.y, &index);

	if (kind == NW_HIT_CAPTION)
		return HTCAPTION;

	return HTCLIENT;
}

static LRESULT CALLBACK _dash_wndproc (
	_In_ HWND hwnd,
	_In_ UINT msg,
	_In_ WPARAM wparam,
	_In_ LPARAM lparam
)
{
	switch (msg)
	{
		case WM_CREATE:
		{
			_dash_applyframe (hwnd);

			dash_anim_start = GetTickCount64 ();
			dash_open_tick = dash_anim_start;
			dash_page_tick = dash_anim_start;
			dash_refresh_ticks = 0;

			_dash_refreshshields ();
			_dash_refreshapps ();

			// first run: choose a protection level
			if (!_r_config_getboolean (DASH_CONFIG_ONBOARDED, FALSE))
			{
				dash_ui.is_onboarding = TRUE;
				dash_ui.onboard_level = 1;
			}

			SetTimer (hwnd, DASH_TIMER_FRAME, DASH_FRAME_MS, NULL);
			SetTimer (hwnd, DASH_TIMER_REFRESH, 1000, NULL);

			// recalculate the frame now that WM_NCCALCSIZE is handled
			SetWindowPos (hwnd, NULL, 0, 0, 0, 0, SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);

			return 0;
		}

		case WM_NCCALCSIZE:
		{
			if (wparam)
			{
				// borderless client; keep it on screen while maximized
				if (IsZoomed (hwnd))
				{
					LPNCCALCSIZE_PARAMS params = (LPNCCALCSIZE_PARAMS)lparam;
					INT frame_x = GetSystemMetrics (SM_CXFRAME) + GetSystemMetrics (SM_CXPADDEDBORDER);
					INT frame_y = GetSystemMetrics (SM_CYFRAME) + GetSystemMetrics (SM_CXPADDEDBORDER);

					params->rgrc[0].left += frame_x;
					params->rgrc[0].right -= frame_x;
					params->rgrc[0].top += frame_y;
					params->rgrc[0].bottom -= frame_y;
				}

				return 0;
			}

			break;
		}

		case WM_NCHITTEST:
		{
			return _dash_nchittest (hwnd, lparam);
		}

		case WM_NCACTIVATE:
		{
			dash_ui.is_active = (BOOL)wparam;
			InvalidateRect (hwnd, NULL, FALSE);

			// prevent the default frame from being drawn
			return DefWindowProcW (hwnd, msg, wparam, -1);
		}

		case WM_TIMER:
		{
			if (wparam == DASH_TIMER_FRAME)
			{
				InvalidateRect (hwnd, NULL, FALSE);
			}
			else if (wparam == DASH_TIMER_REFRESH)
			{
				dash_refresh_ticks += 1;

				_dash_refreshshields ();
				_dash_refreshapps ();

				// signature info is resolved in the background
				if (dash_ui.page == NW_PAGE_APPDETAIL && !dash_detail_signer[0])
					_dash_refreshsigner ();

				if (dash_refresh_ticks % DASH_SAVE_INTERVAL == 0)
					_app_dashboard_save ();
			}

			return 0;
		}

		case WM_ERASEBKGND:
		{
			return 1;
		}

		case WM_PAINT:
		{
			_dash_paint (hwnd);
			return 0;
		}

		case WM_SIZE:
		{
			InvalidateRect (hwnd, NULL, FALSE);
			return 0;
		}

		case WM_GETMINMAXINFO:
		{
			LPMINMAXINFO mmi = (LPMINMAXINFO)lparam;
			LONG dpi_value = _r_dc_getwindowdpi (hwnd);

			mmi->ptMinTrackSize.x = _r_dc_getdpi (1060, dpi_value);
			mmi->ptMinTrackSize.y = _r_dc_getdpi (680, dpi_value);

			return 0;
		}

		case WM_DPICHANGED:
		{
			LPRECT suggested = (LPRECT)lparam;

			SetWindowPos (hwnd, NULL, suggested->left, suggested->top, suggested->right - suggested->left, suggested->bottom - suggested->top, SWP_NOZORDER | SWP_NOACTIVATE);

			return 0;
		}

		case WM_MOUSEMOVE:
		{
			INT index = -1;
			INT kind;

			if (!dash_is_tracking)
			{
				TRACKMOUSEEVENT tme = {0};

				tme.cbSize = sizeof (tme);
				tme.dwFlags = TME_LEAVE;
				tme.hwndTrack = hwnd;

				dash_is_tracking = (BOOLEAN)TrackMouseEvent (&tme);
			}

			kind = NwDash_HitTest (GET_X_LPARAM (lparam), GET_Y_LPARAM (lparam), &index);

			if (kind != dash_ui.hover_kind || index != dash_ui.hover_index)
			{
				dash_ui.hover_kind = kind;
				dash_ui.hover_index = index;

				if (kind == NW_HIT_PALETTE_ITEM && index >= 0)
					dash_ui.palette_sel = index;

				InvalidateRect (hwnd, NULL, FALSE);
			}

			return 0;
		}

		case WM_MOUSELEAVE:
		{
			dash_is_tracking = FALSE;

			dash_ui.hover_kind = NW_HIT_NONE;
			dash_ui.hover_index = -1;
			dash_ui.press_kind = NW_HIT_NONE;

			InvalidateRect (hwnd, NULL, FALSE);

			return 0;
		}

		case WM_SETCURSOR:
		{
			if (LOWORD (lparam) == HTCLIENT)
			{
				POINT pt;
				INT index;
				INT kind;

				GetCursorPos (&pt);
				ScreenToClient (hwnd, &pt);

				kind = NwDash_HitTest (pt.x, pt.y, &index);

				if (kind == NW_HIT_SEARCH)
				{
					SetCursor (LoadCursorW (NULL, IDC_IBEAM));
					return TRUE;
				}

				if (kind != NW_HIT_NONE && kind != NW_HIT_CAPTION && kind != NW_HIT_PALETTE_BOX && kind != NW_HIT_PALETTE_SHADE)
				{
					SetCursor (LoadCursorW (NULL, IDC_HAND));
					return TRUE;
				}
			}

			break;
		}

		case WM_LBUTTONDOWN:
		{
			INT index = -1;

			dash_ui.press_kind = NwDash_HitTest (GET_X_LPARAM (lparam), GET_Y_LPARAM (lparam), &index);
			dash_ui.hover_index = index;

			SetFocus (hwnd);

			InvalidateRect (hwnd, NULL, FALSE);

			return 0;
		}

		case WM_LBUTTONUP:
		{
			INT index = -1;
			INT kind;
			INT press_kind = dash_ui.press_kind;

			dash_ui.press_kind = NW_HIT_NONE;

			kind = NwDash_HitTest (GET_X_LPARAM (lparam), GET_Y_LPARAM (lparam), &index);

			// act only when released over the pressed element
			if (kind == press_kind)
			{
				_dash_onclick (hwnd, kind, index);
			}
			else if (IsWindow (hwnd))
			{
				InvalidateRect (hwnd, NULL, FALSE);
			}

			return 0;
		}

		case WM_MOUSEWHEEL:
		{
			FLOAT step = (FLOAT)_r_dc_getdpi (72, _r_dc_getwindowdpi (hwnd));

			if (dash_ui.is_palette || dash_ui.is_onboarding)
				return 0;

			_dash_scroll (hwnd, -(FLOAT)GET_WHEEL_DELTA_WPARAM (wparam) / (FLOAT)WHEEL_DELTA * step);

			return 0;
		}

		case WM_CHAR:
		{
			SIZE_T length;

			if (dash_ui.is_onboarding)
				break;

			if (dash_ui.is_palette)
			{
				length = wcslen (dash_ui.palette_query);

				if (wparam == VK_BACK)
				{
					if (length)
						dash_ui.palette_query[length - 1] = UNICODE_NULL;
				}
				else if (wparam >= 0x20 && wparam != 0x7F)
				{
					if (length + 1 < RTL_NUMBER_OF (dash_ui.palette_query))
					{
						dash_ui.palette_query[length] = (WCHAR)wparam;
						dash_ui.palette_query[length + 1] = UNICODE_NULL;
					}
				}
				else
				{
					break;
				}

				dash_ui.palette_sel = 0;

				InvalidateRect (hwnd, NULL, FALSE);

				return 0;
			}

			if (dash_ui.page == NW_PAGE_RULEEDIT)
			{
				if (dash_ui.edit_focus < 0 || (wparam != VK_BACK && (wparam < 0x20 || wparam == 0x7F)))
					break;

				_dash_edit_type ((WCHAR)wparam);

				InvalidateRect (hwnd, NULL, FALSE);

				return 0;
			}

			if (dash_ui.page != NW_PAGE_APPS)
				break;

			length = wcslen (dash_ui.search);

			if (wparam == VK_BACK)
			{
				if (length)
					dash_ui.search[length - 1] = UNICODE_NULL;
			}
			else if (wparam >= 0x20 && wparam != 0x7F)
			{
				if (length + 1 < RTL_NUMBER_OF (dash_ui.search))
				{
					dash_ui.search[length] = (WCHAR)wparam;
					dash_ui.search[length + 1] = UNICODE_NULL;
				}
			}
			else
			{
				break;
			}

			dash_ui.is_searchfocus = TRUE;
			dash_ui.scroll[NW_PAGE_APPS] = 0.0f;

			_dash_buildview ();

			InvalidateRect (hwnd, NULL, FALSE);

			return 0;
		}

		case WM_KEYDOWN:
		{
			BOOLEAN is_ctrl = (GetKeyState (VK_CONTROL) < 0);

			if (dash_ui.is_onboarding)
			{
				if (wparam == VK_LEFT || wparam == VK_RIGHT)
				{
					dash_ui.onboard_level = max (0, min (2, dash_ui.onboard_level + ((wparam == VK_RIGHT) ? 1 : -1)));
				}
				else if (wparam == VK_RETURN)
				{
					_dash_finishonboarding (hwnd, TRUE);
				}
				else
				{
					break;
				}

				InvalidateRect (hwnd, NULL, FALSE);

				return 0;
			}

			if (is_ctrl && wparam == 'K')
			{
				_dash_setpalette (!dash_ui.is_palette);
				InvalidateRect (hwnd, NULL, FALSE);

				return 0;
			}

			if (dash_ui.is_palette)
			{
				if (wparam == VK_ESCAPE)
				{
					_dash_setpalette (FALSE);
				}
				else if (wparam == VK_UP || wparam == VK_DOWN)
				{
					INT count = (INT)dash_palette_count;

					if (count)
						dash_ui.palette_sel = (dash_ui.palette_sel + ((wparam == VK_DOWN) ? 1 : count - 1)) % count;
				}
				else if (wparam == VK_RETURN)
				{
					_dash_runpalette (hwnd, dash_ui.palette_sel);
				}
				else
				{
					break;
				}

				if (IsWindow (hwnd))
					InvalidateRect (hwnd, NULL, FALSE);

				return 0;
			}

			if (dash_ui.page == NW_PAGE_RULEEDIT)
			{
				if (wparam == VK_ESCAPE)
				{
					if (dash_ui.edit_focus >= 0)
						dash_ui.edit_focus = -1;
					else
						_dash_edit_close ();
				}
				else if (wparam == VK_RETURN)
				{
					_dash_edit_save (hwnd);
				}
				else if (wparam == VK_TAB && !dash_edit.is_readonly)
				{
					BOOLEAN is_back = (GetKeyState (VK_SHIFT) < 0);

					if (dash_ui.edit_focus < 0)
						dash_ui.edit_focus = is_back ? NW_RE_FIELD_COUNT - 1 : 0;
					else
						dash_ui.edit_focus = (dash_ui.edit_focus + (is_back ? NW_RE_FIELD_COUNT - 1 : 1)) % NW_RE_FIELD_COUNT;
				}
				else if (is_ctrl && wparam == 'V')
				{
					_dash_edit_paste (hwnd);
				}
				else
				{
					goto keydown_common;
				}

				if (IsWindow (hwnd))
					InvalidateRect (hwnd, NULL, FALSE);

				return 0;
			}

keydown_common:
			if (is_ctrl && wparam >= '1' && wparam <= '8')
			{
				static const INT order[] = {NW_PAGE_OVERVIEW, NW_PAGE_SHIELDS, NW_PAGE_APPS, NW_PAGE_TRAFFIC, NW_PAGE_NETWORK, NW_PAGE_CONNECTIONS, NW_PAGE_RULES, NW_PAGE_SETTINGS};

				_dash_setpage (order[wparam - '1']);
				InvalidateRect (hwnd, NULL, FALSE);

				return 0;
			}

			if (wparam == VK_ESCAPE && dash_ui.page == NW_PAGE_APPDETAIL)
			{
				_dash_setpage (NW_PAGE_APPS);
				InvalidateRect (hwnd, NULL, FALSE);

				return 0;
			}

			if (is_ctrl && wparam == 'F')
			{
				_dash_setpage (NW_PAGE_APPS);
				dash_ui.is_searchfocus = TRUE;

				InvalidateRect (hwnd, NULL, FALSE);

				return 0;
			}

			if (wparam == VK_ESCAPE)
			{
				if (dash_ui.search[0])
				{
					dash_ui.search[0] = UNICODE_NULL;
					_dash_buildview ();
				}

				dash_ui.is_searchfocus = FALSE;

				InvalidateRect (hwnd, NULL, FALSE);

				return 0;
			}

			if (wparam == VK_F5)
			{
				dash_anim_start = GetTickCount64 ();
				return 0;
			}

			if (wparam == VK_PRIOR || wparam == VK_NEXT)
			{
				RECT rect;

				GetClientRect (hwnd, &rect);

				_dash_scroll (hwnd, (FLOAT)((wparam == VK_NEXT) ? 1 : -1) * (FLOAT)(rect.bottom - rect.top) * 0.6f);

				return 0;
			}

			if (wparam == VK_HOME)
			{
				dash_ui.scroll[dash_ui.page] = 0.0f;
				InvalidateRect (hwnd, NULL, FALSE);

				return 0;
			}

			break;
		}

		case WM_DESTROY:
		{
			KillTimer (hwnd, DASH_TIMER_FRAME);
			KillTimer (hwnd, DASH_TIMER_REFRESH);

			_app_dashboard_save ();

			dash_hwnd = NULL;
			dash_is_tracking = FALSE;

			return 0;
		}
	}

	return DefWindowProcW (hwnd, msg, wparam, lparam);
}

VOID _app_dashboard_show (
	_In_ HWND hparent
)
{
	WNDCLASSEXW wcx = {0};
	HINSTANCE hinstance;
	MONITORINFO monitor_info = {0};
	HMONITOR hmonitor;
	RECT parent_rect;
	LONG dpi_value;
	INT width;
	INT height;
	INT x;
	INT y;

	if (dash_hwnd)
	{
		if (IsIconic (dash_hwnd))
			ShowWindow (dash_hwnd, SW_RESTORE);

		SetForegroundWindow (dash_hwnd);

		return;
	}

	hinstance = (HINSTANCE)_r_sys_getimagebase ();

	if (!dash_is_rendererready)
	{
		dash_is_rendererready = (BOOLEAN)NwDash_Startup ();

		if (!dash_is_rendererready)
		{
			_r_show_errormessage (hparent, L"Command center renderer (GDI+) could not be started.", ERROR_NOT_SUPPORTED, NULL, ET_WINDOWS);
			return;
		}
	}

	if (!dash_is_classregistered)
	{
		wcx.cbSize = sizeof (wcx);
		wcx.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
		wcx.lpfnWndProc = &_dash_wndproc;
		wcx.hInstance = hinstance;
		wcx.hCursor = LoadCursorW (NULL, IDC_ARROW);
		wcx.hIcon = LoadIconW (hinstance, MAKEINTRESOURCEW (IDI_MAIN));
		wcx.hIconSm = wcx.hIcon;
		wcx.lpszClassName = DASH_CLASS_NAME;

		if (!RegisterClassExW (&wcx))
			return;

		dash_is_classregistered = TRUE;
	}

	dpi_value = _r_dc_getwindowdpi (hparent);

	width = _r_dc_getdpi (1240, dpi_value);
	height = _r_dc_getdpi (780, dpi_value);

	// center on the monitor of the main window
	hmonitor = MonitorFromWindow (hparent, MONITOR_DEFAULTTOPRIMARY);
	monitor_info.cbSize = sizeof (monitor_info);

	if (GetMonitorInfoW (hmonitor, &monitor_info))
	{
		width = min (width, monitor_info.rcWork.right - monitor_info.rcWork.left);
		height = min (height, monitor_info.rcWork.bottom - monitor_info.rcWork.top);

		x = monitor_info.rcWork.left + ((monitor_info.rcWork.right - monitor_info.rcWork.left) - width) / 2;
		y = monitor_info.rcWork.top + ((monitor_info.rcWork.bottom - monitor_info.rcWork.top) - height) / 2;
	}
	else if (GetWindowRect (hparent, &parent_rect))
	{
		x = parent_rect.left;
		y = parent_rect.top;
	}
	else
	{
		x = CW_USEDEFAULT;
		y = CW_USEDEFAULT;
	}

	dash_ui.hover_kind = NW_HIT_NONE;
	dash_ui.hover_index = -1;
	dash_ui.is_active = TRUE;

	dash_hwnd = CreateWindowExW (
		WS_EX_APPWINDOW,
		DASH_CLASS_NAME,
		APP_NAME,
		WS_OVERLAPPEDWINDOW,
		x,
		y,
		width,
		height,
		NULL,
		NULL,
		hinstance,
		NULL
	);

	if (!dash_hwnd)
		return;

	ShowWindow (dash_hwnd, SW_SHOWNORMAL);
	UpdateWindow (dash_hwnd);
	SetForegroundWindow (dash_hwnd);
}

VOID _app_dashboard_showpage (
	_In_ INT page
)
{
	_app_dashboard_show (_r_app_gethwnd ());

	if (!dash_hwnd)
		return;

	dash_ui.is_palette = FALSE;

	_dash_setpage (page);

	InvalidateRect (dash_hwnd, NULL, FALSE);
}

VOID _app_dashboard_openapp (
	_In_ ULONG_PTR app_hash
)
{
	_app_dashboard_show (_r_app_gethwnd ());

	if (!dash_hwnd || !app_hash)
		return;

	dash_ui.is_palette = FALSE;

	_dash_refreshapps ();
	_dash_opendetail (app_hash);

	InvalidateRect (dash_hwnd, NULL, FALSE);
}

VOID _app_dashboard_newrule (
	_In_ ULONG_PTR app_hash,
	_In_opt_ LPCWSTR name,
	_In_opt_ LPCWSTR remote,
	_In_ FWP_DIRECTION direction,
	_In_ UINT8 protocol,
	_In_ ADDRESS_FAMILY af
)
{
	_app_dashboard_show (_r_app_gethwnd ());

	if (!dash_hwnd)
		return;

	dash_ui.is_palette = FALSE;

	_dash_edit_open (NULL, SIZE_MAX, name, remote, app_hash, direction, protocol, af, NW_PAGE_RULES);

	InvalidateRect (dash_hwnd, NULL, FALSE);
}
VOID _app_dashboard_destroy ()
{
	if (dash_hwnd)
		DestroyWindow (dash_hwnd);

	_app_dashboard_save ();

	_dash_freecaches ();

	if (dash_is_rendererready)
	{
		NwDash_Shutdown ();
		dash_is_rendererready = FALSE;
	}
}
