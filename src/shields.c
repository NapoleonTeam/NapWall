// NapWall - protection shields engine
//
// Shields are extra WFP filters added to the NapWall sublayer while the normal
// filter set is (re)built, plus a few runtime guards:
//   - panic lockdown (global hotkey), blocks every connection except loopback
//   - lateral movement shield, closes inbound worm / remote access ports
//   - dns guard, only the windows resolver may talk dns, dns-over-tls is blocked
//   - self-heal watchdog, restores the filters if something removes them
//   - password lock (PBKDF2-SHA256) before anything weakens protection

#include "global.h"

#include <bcrypt.h>

#pragma comment(lib, "bcrypt.lib")

#define NW_CFG_PANIC L"NwPanicLockdown"
#define NW_CFG_LATERAL L"NwLateralShield"
#define NW_CFG_DNS L"NwDnsGuard"
#define NW_CFG_WATCHDOG L"NwWatchdog"
#define NW_CFG_LOCK L"NwLockHash"

#define NW_MSG_CLASS L"NapWallShields"
#define NW_PROMPT_CLASS L"NapWallPrompt"

#define NW_HOTKEY_ID 0x4E57
#define NW_TIMER_WATCHDOG 1
#define NW_WATCHDOG_MS 3000

#define NW_PBKDF2_ITERATIONS 120000
#define NW_SALT_LENGTH 16
#define NW_HASH_LENGTH 32
#define NW_MAX_ATTEMPTS 5
#define NW_LOCKOUT_MS 30000

// explicit 64-bit weights: above every simplewall filter (uint8 weights map to the top 4 bits)
#define NW_WEIGHT_LOOPBACK 0xFFFFFFFFFFFFFF00ULL
#define NW_WEIGHT_PANIC (NW_WEIGHT_LOOPBACK - 1)
#define NW_WEIGHT_LATERAL (NW_WEIGHT_LOOPBACK - 2)
#define NW_WEIGHT_DNS_ALLOW (NW_WEIGHT_LOOPBACK - 3)
#define NW_WEIGHT_DNS_BLOCK (NW_WEIGHT_LOOPBACK - 4)

static HWND nw_msg_hwnd = NULL;
static HWND nw_main_hwnd = NULL;
static BOOLEAN nw_is_hotkey = FALSE;
static volatile LONG nw_intent = FALSE; // filters are expected to be installed
static volatile LONG nw_heals = 0;

static ULONG nw_failed_attempts = 0;
static ULONG64 nw_lockout_until = 0;

//
// Shield state
//

BOOLEAN _app_shields_haspassword ()
{
	PR_STRING string;
	BOOLEAN is_set;

	string = _r_config_getstring (NW_CFG_LOCK, NULL);

	if (!string)
		return FALSE;

	is_set = (string->length > 8);

	_r_obj_dereference (string);

	return is_set;
}

BOOLEAN _app_shields_isenabled (
	_In_ ULONG shield_id
)
{
	switch (shield_id)
	{
		case NW_SHIELD_CORE:
			return _wfp_isfiltersinstalled ();

		case NW_SHIELD_PANIC:
			return _r_config_getboolean (NW_CFG_PANIC, FALSE);

		case NW_SHIELD_STEALTH:
			return _r_config_getboolean (L"UseStealthMode", TRUE);

		case NW_SHIELD_BOOT:
			return _r_config_getboolean (L"InstallBoottimeFilters", TRUE);

		case NW_SHIELD_LATERAL:
			return _r_config_getboolean (NW_CFG_LATERAL, TRUE);

		case NW_SHIELD_DNS:
			return _r_config_getboolean (NW_CFG_DNS, FALSE);

		case NW_SHIELD_TELEMETRY:
			return (_r_config_getlong (L"BlocklistSpyState", 2) == 2);

		case NW_SHIELD_WATCHDOG:
			return _r_config_getboolean (NW_CFG_WATCHDOG, TRUE);

		case NW_SHIELD_LOCK:
			return _app_shields_haspassword ();
	}

	return FALSE;
}

ULONG _app_shields_getscore ()
{
	static const ULONG filter_shields[] = {NW_SHIELD_STEALTH, NW_SHIELD_BOOT, NW_SHIELD_LATERAL, NW_SHIELD_DNS, NW_SHIELD_TELEMETRY};
	ULONG score = 0;

	// filter based shields only protect while filtering is on
	if (_app_shields_isenabled (NW_SHIELD_CORE))
	{
		score += 30;

		for (ULONG i = 0; i < RTL_NUMBER_OF (filter_shields); i++)
		{
			if (_app_shields_isenabled (filter_shields[i]))
				score += 10;
		}
	}

	if (_app_shields_isenabled (NW_SHIELD_WATCHDOG))
		score += 10;

	if (_app_shields_isenabled (NW_SHIELD_LOCK))
		score += 10;

	return min (score, 100);
}

ULONG _app_shields_gethealcount ()
{
	return (ULONG)nw_heals;
}

VOID _app_shields_onuserdisable ()
{
	InterlockedExchange (&nw_intent, FALSE);
}

static VOID _nw_reapply (
	_In_ BOOLEAN is_forceinstall
)
{
	HWND hwnd = nw_main_hwnd ? nw_main_hwnd : _r_app_gethwnd ();

	if (!hwnd)
		return;

	if (is_forceinstall || _wfp_isfiltersinstalled ())
		_app_changefilters (hwnd, TRUE, TRUE);
}

//
// Filters
//

static VOID _nw_addfilter (
	_In_ HANDLE engine_handle,
	_In_ LPCWSTR name,
	_In_ LPCGUID layer_id,
	_In_reads_opt_ (count) FWPM_FILTER_CONDITION0 *conditions,
	_In_ UINT32 count,
	_In_ UINT64 weight,
	_In_ FWP_ACTION_TYPE action,
	_Inout_ PR_ARRAY guids
)
{
	FWPM_FILTER0 filter = {0};
	WCHAR description[128];
	UINT64 weight_value = weight;
	UINT64 filter_id;
	ULONG status;

	_r_math_generateguid (&filter.filterKey);

	_r_str_printf (description, RTL_NUMBER_OF (description), L"NapWall\\%s", name);

	// hard decision, callouts can not override it
	filter.flags = FWPM_FILTER_FLAG_CLEAR_ACTION_RIGHT;

	if (!config.is_filterstemporary)
		filter.flags |= FWPM_FILTER_FLAG_PERSISTENT;

	if (_r_sys_isosversiongreaterorequal (WINDOWS_8))
		filter.flags |= FWPM_FILTER_FLAG_INDEXED;

	filter.displayData.name = (LPWSTR)_r_app_getname ();
	filter.displayData.description = description;

	RtlCopyMemory (&filter.subLayerKey, &GUID_WfpSublayer, sizeof (GUID));
	RtlCopyMemory (&filter.layerKey, layer_id, sizeof (GUID));

	filter.providerKey = (LPGUID)&GUID_WfpProvider;

	filter.weight.type = FWP_UINT64;
	filter.weight.uint64 = &weight_value;

	filter.action.type = action;

	if (count && conditions)
	{
		filter.numFilterConditions = count;
		filter.filterCondition = conditions;
	}

	status = FwpmFilterAdd0 (engine_handle, &filter, NULL, &filter_id);

	if (status == ERROR_SUCCESS)
	{
		_r_obj_addarrayitem (guids, &filter.filterKey);
	}
	else
	{
		_r_log_v (LOG_LEVEL_ERROR, &GUID_TrayIcon, L"FwpmFilterAdd0", status, L"%s", description);
	}
}

static VOID _nw_createpanic (
	_In_ HANDLE engine_handle,
	_Inout_ PR_ARRAY guids
)
{
	LPCGUID layers[] = {
		&FWPM_LAYER_ALE_AUTH_CONNECT_V4,
		&FWPM_LAYER_ALE_AUTH_CONNECT_V6,
		&FWPM_LAYER_ALE_AUTH_RECV_ACCEPT_V4,
		&FWPM_LAYER_ALE_AUTH_RECV_ACCEPT_V6
	};

	FWPM_FILTER_CONDITION0 fwfc[1] = {0};

	// keep loopback (local ipc) alive, everything else is dropped
	fwfc[0].fieldKey = FWPM_CONDITION_FLAGS;
	fwfc[0].matchType = FWP_MATCH_FLAGS_ANY_SET;
	fwfc[0].conditionValue.type = FWP_UINT32;
	fwfc[0].conditionValue.uint32 = FWP_CONDITION_FLAG_IS_LOOPBACK;

	if (_r_sys_isosversiongreaterorequal (WINDOWS_8))
		fwfc[0].conditionValue.uint32 |= FWP_CONDITION_FLAG_IS_APPCONTAINER_LOOPBACK;

	for (ULONG i = 0; i < RTL_NUMBER_OF (layers); i++)
	{
		_nw_addfilter (engine_handle, L"PanicLoopback", layers[i], fwfc, 1, NW_WEIGHT_LOOPBACK, FWP_ACTION_PERMIT, guids);
		_nw_addfilter (engine_handle, L"PanicLockdown", layers[i], NULL, 0, NW_WEIGHT_PANIC, FWP_ACTION_BLOCK, guids);
	}
}

static VOID _nw_createlateral (
	_In_ HANDLE engine_handle,
	_Inout_ PR_ARRAY guids
)
{
	// rpc, netbios, smb, rdp, winrm, telnet, vnc, ssdp, llmnr, wsd
	static const UINT16 ports[] = {135, 137, 138, 139, 445, 3389, 5985, 5986, 23, 5900, 1900, 5355, 5357, 5358};

	FWPM_FILTER_CONDITION0 fwfc[RTL_NUMBER_OF (ports)] = {0};

	// conditions with the same field are OR'ed by the filter engine
	for (ULONG i = 0; i < RTL_NUMBER_OF (ports); i++)
	{
		fwfc[i].fieldKey = FWPM_CONDITION_IP_LOCAL_PORT;
		fwfc[i].matchType = FWP_MATCH_EQUAL;
		fwfc[i].conditionValue.type = FWP_UINT16;
		fwfc[i].conditionValue.uint16 = ports[i];
	}

	_nw_addfilter (engine_handle, L"LateralShield", &FWPM_LAYER_ALE_AUTH_RECV_ACCEPT_V4, fwfc, RTL_NUMBER_OF (ports), NW_WEIGHT_LATERAL, FWP_ACTION_BLOCK, guids);
	_nw_addfilter (engine_handle, L"LateralShield", &FWPM_LAYER_ALE_AUTH_RECV_ACCEPT_V6, fwfc, RTL_NUMBER_OF (ports), NW_WEIGHT_LATERAL, FWP_ACTION_BLOCK, guids);
}

static VOID _nw_creatednsguard (
	_In_ HANDLE engine_handle,
	_Inout_ PR_ARRAY guids
)
{
	FWPM_FILTER_CONDITION0 fwfc[2] = {0};
	WCHAR system_path[MAX_PATH];
	PR_STRING svchost_path;
	PVOID byte_blob = NULL;
	UINT length;

	// 1) the windows dns client (svchost) may use plain dns
	length = GetSystemDirectoryW (system_path, RTL_NUMBER_OF (system_path));

	if (length && length < RTL_NUMBER_OF (system_path) - 16)
	{
		_r_str_append (system_path, RTL_NUMBER_OF (system_path), L"\\svchost.exe");

		svchost_path = _r_obj_createstring (system_path);

		if (NT_SUCCESS (_FwpmGetAppIdFromFileName1 (svchost_path, DATA_APP_REGULAR, &byte_blob)))
		{
			fwfc[0].fieldKey = FWPM_CONDITION_ALE_APP_ID;
			fwfc[0].matchType = FWP_MATCH_EQUAL;
			fwfc[0].conditionValue.type = FWP_BYTE_BLOB_TYPE;
			fwfc[0].conditionValue.byteBlob = byte_blob;

			fwfc[1].fieldKey = FWPM_CONDITION_IP_REMOTE_PORT;
			fwfc[1].matchType = FWP_MATCH_EQUAL;
			fwfc[1].conditionValue.type = FWP_UINT16;
			fwfc[1].conditionValue.uint16 = 53;

			_nw_addfilter (engine_handle, L"DnsGuardResolver", &FWPM_LAYER_ALE_AUTH_CONNECT_V4, fwfc, 2, NW_WEIGHT_DNS_ALLOW, FWP_ACTION_PERMIT, guids);
			_nw_addfilter (engine_handle, L"DnsGuardResolver", &FWPM_LAYER_ALE_AUTH_CONNECT_V6, fwfc, 2, NW_WEIGHT_DNS_ALLOW, FWP_ACTION_PERMIT, guids);

			ByteBlobFree (&byte_blob);
		}

		_r_obj_dereference (svchost_path);
	}

	// 2) everybody else: no direct dns (53) and no dns-over-tls (853)
	RtlZeroMemory (fwfc, sizeof (fwfc));

	fwfc[0].fieldKey = FWPM_CONDITION_IP_REMOTE_PORT;
	fwfc[0].matchType = FWP_MATCH_EQUAL;
	fwfc[0].conditionValue.type = FWP_UINT16;
	fwfc[0].conditionValue.uint16 = 53;

	fwfc[1].fieldKey = FWPM_CONDITION_IP_REMOTE_PORT;
	fwfc[1].matchType = FWP_MATCH_EQUAL;
	fwfc[1].conditionValue.type = FWP_UINT16;
	fwfc[1].conditionValue.uint16 = 853;

	_nw_addfilter (engine_handle, L"DnsGuard", &FWPM_LAYER_ALE_AUTH_CONNECT_V4, fwfc, 2, NW_WEIGHT_DNS_BLOCK, FWP_ACTION_BLOCK, guids);
	_nw_addfilter (engine_handle, L"DnsGuard", &FWPM_LAYER_ALE_AUTH_CONNECT_V6, fwfc, 2, NW_WEIGHT_DNS_BLOCK, FWP_ACTION_BLOCK, guids);
}

VOID _app_shields_createfilters (
	_In_ HANDLE engine_handle,
	_Inout_ PR_ARRAY guids
)
{
	if (_app_shields_isenabled (NW_SHIELD_PANIC))
		_nw_createpanic (engine_handle, guids);

	if (_app_shields_isenabled (NW_SHIELD_LATERAL))
		_nw_createlateral (engine_handle, guids);

	if (_app_shields_isenabled (NW_SHIELD_DNS))
		_nw_creatednsguard (engine_handle, guids);
}

//
// Password (PBKDF2-SHA256, random salt)
//

static VOID _nw_tohex (
	_In_reads_bytes_ (length) const BYTE *data,
	_In_ ULONG length,
	_Out_writes_ (buffer_length) LPWSTR buffer,
	_In_ ULONG buffer_length
)
{
	static const WCHAR digits[] = L"0123456789abcdef";
	ULONG pos = 0;

	for (ULONG i = 0; i < length && pos + 2 < buffer_length; i++)
	{
		buffer[pos++] = digits[data[i] >> 4];
		buffer[pos++] = digits[data[i] & 0x0F];
	}

	buffer[pos] = UNICODE_NULL;
}

static BOOLEAN _nw_fromhex (
	_In_ LPCWSTR text,
	_In_ ULONG text_length,
	_Out_writes_bytes_ (length) BYTE *data,
	_In_ ULONG length
)
{
	if (text_length != length * 2)
		return FALSE;

	for (ULONG i = 0; i < length; i++)
	{
		BYTE value = 0;

		for (ULONG j = 0; j < 2; j++)
		{
			WCHAR ch = text[i * 2 + j];

			value <<= 4;

			if (ch >= L'0' && ch <= L'9')
				value |= (BYTE)(ch - L'0');
			else if (ch >= L'a' && ch <= L'f')
				value |= (BYTE)(ch - L'a' + 10);
			else if (ch >= L'A' && ch <= L'F')
				value |= (BYTE)(ch - L'A' + 10);
			else
				return FALSE;
		}

		data[i] = value;
	}

	return TRUE;
}

static BOOLEAN _nw_derivekey (
	_In_ LPCWSTR password,
	_In_reads_bytes_ (NW_SALT_LENGTH) const BYTE *salt,
	_Out_writes_bytes_ (NW_HASH_LENGTH) BYTE *out_hash
)
{
	BCRYPT_ALG_HANDLE hprov = NULL;
	NTSTATUS status;

	status = BCryptOpenAlgorithmProvider (&hprov, BCRYPT_SHA256_ALGORITHM, NULL, BCRYPT_ALG_HANDLE_HMAC_FLAG);

	if (!NT_SUCCESS (status))
		return FALSE;

	status = BCryptDeriveKeyPBKDF2 (
		hprov,
		(PUCHAR)password,
		(ULONG)(wcslen (password) * sizeof (WCHAR)),
		(PUCHAR)salt,
		NW_SALT_LENGTH,
		NW_PBKDF2_ITERATIONS,
		out_hash,
		NW_HASH_LENGTH,
		0
	);

	BCryptCloseAlgorithmProvider (hprov, 0);

	return NT_SUCCESS (status);
}

static BOOLEAN _nw_storepassword (
	_In_ LPCWSTR password
)
{
	BYTE salt[NW_SALT_LENGTH];
	BYTE hash[NW_HASH_LENGTH];
	WCHAR salt_hex[NW_SALT_LENGTH * 2 + 1];
	WCHAR hash_hex[NW_HASH_LENGTH * 2 + 1];
	WCHAR value[160];

	if (!NT_SUCCESS (BCryptGenRandom (NULL, salt, sizeof (salt), BCRYPT_USE_SYSTEM_PREFERRED_RNG)))
		return FALSE;

	if (!_nw_derivekey (password, salt, hash))
		return FALSE;

	_nw_tohex (salt, sizeof (salt), salt_hex, RTL_NUMBER_OF (salt_hex));
	_nw_tohex (hash, sizeof (hash), hash_hex, RTL_NUMBER_OF (hash_hex));

	_r_str_printf (value, RTL_NUMBER_OF (value), L"v1$%s$%s", salt_hex, hash_hex);

	_r_config_setstring (NW_CFG_LOCK, value);

	SecureZeroMemory (hash, sizeof (hash));

	return TRUE;
}

static BOOLEAN _nw_checkpassword (
	_In_ LPCWSTR password
)
{
	BYTE salt[NW_SALT_LENGTH];
	BYTE stored[NW_HASH_LENGTH];
	BYTE hash[NW_HASH_LENGTH];
	PR_STRING string;
	LPCWSTR salt_ptr;
	LPCWSTR hash_ptr;
	BYTE diff = 0;
	BOOLEAN is_valid = FALSE;

	string = _r_config_getstring (NW_CFG_LOCK, NULL);

	if (!string)
		return FALSE;

	// "v1$<salt hex>$<hash hex>"
	if (string->length / sizeof (WCHAR) == 3 + NW_SALT_LENGTH * 2 + 1 + NW_HASH_LENGTH * 2 && string->buffer[0] == L'v' && string->buffer[1] == L'1' && string->buffer[2] == L'$')
	{
		salt_ptr = string->buffer + 3;
		hash_ptr = salt_ptr + NW_SALT_LENGTH * 2 + 1;

		if (_nw_fromhex (salt_ptr, NW_SALT_LENGTH * 2, salt, sizeof (salt)) && _nw_fromhex (hash_ptr, NW_HASH_LENGTH * 2, stored, sizeof (stored)))
		{
			if (_nw_derivekey (password, salt, hash))
			{
				// constant time compare
				for (ULONG i = 0; i < NW_HASH_LENGTH; i++)
					diff |= (BYTE)(hash[i] ^ stored[i]);

				is_valid = (diff == 0);
			}
		}
	}

	SecureZeroMemory (hash, sizeof (hash));

	_r_obj_dereference (string);

	return is_valid;
}

//
// Password prompt (custom modal window)
//

typedef struct _NW_PROMPT
{
	HWND hwnd;
	HWND hedit1;
	HWND hedit2;
	HFONT hfont;
	HFONT hfont_title;
	HFONT hfont_small;
	HBRUSH hbrush_edit;
	LPCWSTR title;
	LPCWSTR reason;
	WCHAR error[128];
	RECT rect_ok;
	RECT rect_cancel;
	RECT rect_edit1;
	RECT rect_edit2;
	INT hover; // 1 ok, 2 cancel
	BOOLEAN is_new;
	BOOLEAN is_done;
	BOOLEAN is_ok;
} NW_PROMPT, *PNW_PROMPT;

#define NW_CLR_BG RGB (0x0E, 0x0D, 0x10)
#define NW_CLR_FIELD RGB (0x17, 0x15, 0x18)
#define NW_CLR_BORDER RGB (0x3A, 0x22, 0x28)
#define NW_CLR_CRIMSON RGB (0xE0, 0x1E, 0x2E)
#define NW_CLR_HOT RGB (0xFF, 0x3B, 0x4E)
#define NW_CLR_TEXT RGB (0xEE, 0xEC, 0xEE)
#define NW_CLR_DIM RGB (0x96, 0x90, 0x98)

static VOID _nw_prompt_fill (
	_In_ HDC hdc,
	_In_ const RECT *rect,
	_In_ COLORREF color
)
{
	HBRUSH hbrush = CreateSolidBrush (color);

	FillRect (hdc, rect, hbrush);
	DeleteObject (hbrush);
}

static VOID _nw_prompt_frame (
	_In_ HDC hdc,
	_In_ const RECT *rect,
	_In_ COLORREF color
)
{
	HBRUSH hbrush = CreateSolidBrush (color);

	FrameRect (hdc, rect, hbrush);
	DeleteObject (hbrush);
}

static VOID _nw_prompt_paint (
	_In_ PNW_PROMPT prompt
)
{
	PAINTSTRUCT ps;
	RECT rect;
	RECT text_rect;
	HDC hdc;
	LONG dpi;

	hdc = BeginPaint (prompt->hwnd, &ps);

	if (!hdc)
		return;

	dpi = _r_dc_getwindowdpi (prompt->hwnd);

	GetClientRect (prompt->hwnd, &rect);

	_nw_prompt_fill (hdc, &rect, NW_CLR_BG);

	// crimson accent line on top and a hairline border
	text_rect = rect;
	text_rect.bottom = text_rect.top + _r_dc_getdpi (3, dpi);
	_nw_prompt_fill (hdc, &text_rect, NW_CLR_CRIMSON);

	_nw_prompt_frame (hdc, &rect, NW_CLR_BORDER);

	SetBkMode (hdc, TRANSPARENT);

	// title
	SelectObject (hdc, prompt->hfont_title);
	SetTextColor (hdc, NW_CLR_TEXT);

	SetRect (&text_rect, _r_dc_getdpi (28, dpi), _r_dc_getdpi (22, dpi), rect.right - _r_dc_getdpi (28, dpi), _r_dc_getdpi (54, dpi));
	DrawTextW (hdc, prompt->title, -1, &text_rect, DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);

	// reason
	SelectObject (hdc, prompt->hfont);
	SetTextColor (hdc, NW_CLR_DIM);

	SetRect (&text_rect, _r_dc_getdpi (28, dpi), _r_dc_getdpi (56, dpi), rect.right - _r_dc_getdpi (28, dpi), _r_dc_getdpi (96, dpi));
	DrawTextW (hdc, prompt->reason, -1, &text_rect, DT_LEFT | DT_WORDBREAK | DT_END_ELLIPSIS);

	// field frames
	{
		RECT frame = prompt->rect_edit1;

		InflateRect (&frame, _r_dc_getdpi (10, dpi), _r_dc_getdpi (8, dpi));
		_nw_prompt_fill (hdc, &frame, NW_CLR_FIELD);
		_nw_prompt_frame (hdc, &frame, (GetFocus () == prompt->hedit1) ? NW_CLR_CRIMSON : NW_CLR_BORDER);

		SelectObject (hdc, prompt->hfont_small);
		SetTextColor (hdc, NW_CLR_DIM);

		SetRect (&text_rect, frame.left, frame.top - _r_dc_getdpi (20, dpi), frame.right, frame.top - _r_dc_getdpi (2, dpi));
		DrawTextW (hdc, prompt->is_new ? L"NEW PASSWORD" : L"PASSWORD", -1, &text_rect, DT_LEFT | DT_SINGLELINE | DT_BOTTOM);

		if (prompt->hedit2)
		{
			frame = prompt->rect_edit2;

			InflateRect (&frame, _r_dc_getdpi (10, dpi), _r_dc_getdpi (8, dpi));
			_nw_prompt_fill (hdc, &frame, NW_CLR_FIELD);
			_nw_prompt_frame (hdc, &frame, (GetFocus () == prompt->hedit2) ? NW_CLR_CRIMSON : NW_CLR_BORDER);

			SetRect (&text_rect, frame.left, frame.top - _r_dc_getdpi (20, dpi), frame.right, frame.top - _r_dc_getdpi (2, dpi));
			DrawTextW (hdc, L"CONFIRM PASSWORD", -1, &text_rect, DT_LEFT | DT_SINGLELINE | DT_BOTTOM);
		}
	}

	// error line
	if (prompt->error[0])
	{
		SelectObject (hdc, prompt->hfont_small);
		SetTextColor (hdc, NW_CLR_HOT);

		SetRect (&text_rect, _r_dc_getdpi (28, dpi), prompt->rect_ok.top - _r_dc_getdpi (30, dpi), rect.right - _r_dc_getdpi (28, dpi), prompt->rect_ok.top - _r_dc_getdpi (8, dpi));
		DrawTextW (hdc, prompt->error, -1, &text_rect, DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
	}

	// buttons
	SelectObject (hdc, prompt->hfont);

	_nw_prompt_fill (hdc, &prompt->rect_ok, (prompt->hover == 1) ? NW_CLR_HOT : NW_CLR_CRIMSON);
	SetTextColor (hdc, RGB (0xFF, 0xFF, 0xFF));
	DrawTextW (hdc, prompt->is_new ? L"Set password" : L"Unlock", -1, &prompt->rect_ok, DT_CENTER | DT_SINGLELINE | DT_VCENTER);

	_nw_prompt_fill (hdc, &prompt->rect_cancel, (prompt->hover == 2) ? RGB (0x24, 0x21, 0x26) : NW_CLR_BG);
	_nw_prompt_frame (hdc, &prompt->rect_cancel, NW_CLR_BORDER);
	SetTextColor (hdc, NW_CLR_DIM);
	DrawTextW (hdc, L"Cancel", -1, &prompt->rect_cancel, DT_CENTER | DT_SINGLELINE | DT_VCENTER);

	EndPaint (prompt->hwnd, &ps);
}

static VOID _nw_prompt_submit (
	_In_ PNW_PROMPT prompt
)
{
	WCHAR password[128] = {0};
	WCHAR confirm[128] = {0};
	ULONG64 now;

	now = GetTickCount64 ();

	if (!prompt->is_new && now < nw_lockout_until)
	{
		_r_str_printf (prompt->error, RTL_NUMBER_OF (prompt->error), L"Too many attempts. Try again in %" TEXT (PRIu64) L" seconds.", (nw_lockout_until - now) / 1000 + 1);
		InvalidateRect (prompt->hwnd, NULL, FALSE);
		return;
	}

	GetWindowTextW (prompt->hedit1, password, RTL_NUMBER_OF (password));

	if (prompt->is_new)
	{
		GetWindowTextW (prompt->hedit2, confirm, RTL_NUMBER_OF (confirm));

		if (wcslen (password) < 4)
		{
			_r_str_copy (prompt->error, RTL_NUMBER_OF (prompt->error), L"Use at least 4 characters.");
		}
		else if (wcscmp (password, confirm) != 0)
		{
			_r_str_copy (prompt->error, RTL_NUMBER_OF (prompt->error), L"Passwords do not match.");
		}
		else if (!_nw_storepassword (password))
		{
			_r_str_copy (prompt->error, RTL_NUMBER_OF (prompt->error), L"Could not store the password.");
		}
		else
		{
			prompt->is_ok = TRUE;
			prompt->is_done = TRUE;
		}
	}
	else
	{
		if (_nw_checkpassword (password))
		{
			nw_failed_attempts = 0;

			prompt->is_ok = TRUE;
			prompt->is_done = TRUE;
		}
		else
		{
			nw_failed_attempts += 1;

			if (nw_failed_attempts >= NW_MAX_ATTEMPTS)
			{
				nw_failed_attempts = 0;
				nw_lockout_until = now + NW_LOCKOUT_MS;

				_r_str_copy (prompt->error, RTL_NUMBER_OF (prompt->error), L"Too many attempts. Locked for 30 seconds.");
			}
			else
			{
				_r_str_printf (prompt->error, RTL_NUMBER_OF (prompt->error), L"Wrong password (%" TEXT (PRIu32) L" of %d).", nw_failed_attempts, NW_MAX_ATTEMPTS);
			}

			SetWindowTextW (prompt->hedit1, L"");
			SetFocus (prompt->hedit1);
		}
	}

	SecureZeroMemory (password, sizeof (password));
	SecureZeroMemory (confirm, sizeof (confirm));

	InvalidateRect (prompt->hwnd, NULL, FALSE);
}

static LRESULT CALLBACK _nw_prompt_wndproc (
	_In_ HWND hwnd,
	_In_ UINT msg,
	_In_ WPARAM wparam,
	_In_ LPARAM lparam
)
{
	PNW_PROMPT prompt = (PNW_PROMPT)GetWindowLongPtrW (hwnd, GWLP_USERDATA);

	switch (msg)
	{
		case WM_NCCREATE:
		{
			LPCREATESTRUCTW cs = (LPCREATESTRUCTW)lparam;

			SetWindowLongPtrW (hwnd, GWLP_USERDATA, (LONG_PTR)cs->lpCreateParams);

			break;
		}

		case WM_ERASEBKGND:
		{
			return 1;
		}

		case WM_PAINT:
		{
			if (prompt)
			{
				_nw_prompt_paint (prompt);
				return 0;
			}

			break;
		}

		case WM_CTLCOLOREDIT:
		{
			if (prompt)
			{
				SetTextColor ((HDC)wparam, NW_CLR_TEXT);
				SetBkColor ((HDC)wparam, NW_CLR_FIELD);

				return (LRESULT)prompt->hbrush_edit;
			}

			break;
		}

		case WM_COMMAND:
		{
			// repaint focus frames
			if (prompt && (HIWORD (wparam) == EN_SETFOCUS || HIWORD (wparam) == EN_KILLFOCUS))
				InvalidateRect (hwnd, NULL, FALSE);

			break;
		}

		case WM_MOUSEMOVE:
		{
			POINT pt = {GET_X_LPARAM (lparam), GET_Y_LPARAM (lparam)};
			INT hover = 0;

			if (!prompt)
				break;

			if (PtInRect (&prompt->rect_ok, pt))
				hover = 1;
			else if (PtInRect (&prompt->rect_cancel, pt))
				hover = 2;

			if (hover != prompt->hover)
			{
				prompt->hover = hover;
				InvalidateRect (hwnd, NULL, FALSE);
			}

			SetCursor (LoadCursorW (NULL, hover ? IDC_HAND : IDC_ARROW));

			return 0;
		}

		case WM_LBUTTONDOWN:
		{
			POINT pt = {GET_X_LPARAM (lparam), GET_Y_LPARAM (lparam)};

			if (!prompt)
				break;

			if (PtInRect (&prompt->rect_ok, pt))
			{
				_nw_prompt_submit (prompt);
			}
			else if (PtInRect (&prompt->rect_cancel, pt))
			{
				prompt->is_done = TRUE;
			}
			else
			{
				// drag the prompt by its body
				ReleaseCapture ();
				SendMessageW (hwnd, WM_NCLBUTTONDOWN, HTCAPTION, 0);
			}

			return 0;
		}

		case WM_CLOSE:
		{
			if (prompt)
				prompt->is_done = TRUE;

			return 0;
		}
	}

	return DefWindowProcW (hwnd, msg, wparam, lparam);
}

static HFONT _nw_createfont (
	_In_ LONG dpi,
	_In_ INT size,
	_In_ INT weight
)
{
	return CreateFontW (-_r_dc_getdpi (size, dpi), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
}

static BOOLEAN _nw_prompt_run (
	_In_opt_ HWND hparent,
	_In_ LPCWSTR title,
	_In_ LPCWSTR reason,
	_In_ BOOLEAN is_new
)
{
	static BOOLEAN is_classregistered = FALSE;

	NW_PROMPT prompt = {0};
	WNDCLASSEXW wcx = {0};
	HINSTANCE hinstance;
	MONITORINFO monitor_info = {0};
	HMONITOR hmonitor;
	RECT parent_rect;
	MSG msg;
	LONG dpi;
	INT width;
	INT height;
	INT x;
	INT y;
	INT field_w;
	BOOLEAN is_quit = FALSE;
	WPARAM quit_code = 0;
	BOOLEAN is_parentenabled = FALSE;

	hinstance = (HINSTANCE)_r_sys_getimagebase ();

	if (!is_classregistered)
	{
		wcx.cbSize = sizeof (wcx);
		wcx.style = CS_DROPSHADOW;
		wcx.lpfnWndProc = &_nw_prompt_wndproc;
		wcx.hInstance = hinstance;
		wcx.hCursor = LoadCursorW (NULL, IDC_ARROW);
		wcx.lpszClassName = NW_PROMPT_CLASS;

		if (!RegisterClassExW (&wcx))
			return FALSE;

		is_classregistered = TRUE;
	}

	dpi = hparent ? _r_dc_getwindowdpi (hparent) : _r_dc_getdpivalue (NULL, NULL);

	width = _r_dc_getdpi (440, dpi);
	height = _r_dc_getdpi (is_new ? 330 : 260, dpi);

	// center on the parent (or on the primary work area)
	if (hparent && IsWindowVisible (hparent) && !IsIconic (hparent) && GetWindowRect (hparent, &parent_rect))
	{
		x = parent_rect.left + ((parent_rect.right - parent_rect.left) - width) / 2;
		y = parent_rect.top + ((parent_rect.bottom - parent_rect.top) - height) / 2;
	}
	else
	{
		POINT pt = {0};

		GetCursorPos (&pt);

		hmonitor = MonitorFromPoint (pt, MONITOR_DEFAULTTOPRIMARY);
		monitor_info.cbSize = sizeof (monitor_info);
		GetMonitorInfoW (hmonitor, &monitor_info);

		x = monitor_info.rcWork.left + ((monitor_info.rcWork.right - monitor_info.rcWork.left) - width) / 2;
		y = monitor_info.rcWork.top + ((monitor_info.rcWork.bottom - monitor_info.rcWork.top) - height) / 2;
	}

	prompt.title = title;
	prompt.reason = reason;
	prompt.is_new = is_new;

	prompt.hfont = _nw_createfont (dpi, 13, FW_NORMAL);
	prompt.hfont_title = _nw_createfont (dpi, 19, FW_SEMIBOLD);
	prompt.hfont_small = _nw_createfont (dpi, 10, FW_SEMIBOLD);
	prompt.hbrush_edit = CreateSolidBrush (NW_CLR_FIELD);

	field_w = width - _r_dc_getdpi (56 + 20, dpi);

	SetRect (&prompt.rect_edit1, _r_dc_getdpi (38, dpi), _r_dc_getdpi (128, dpi), _r_dc_getdpi (38, dpi) + field_w, _r_dc_getdpi (150, dpi));

	if (is_new)
		SetRect (&prompt.rect_edit2, _r_dc_getdpi (38, dpi), _r_dc_getdpi (198, dpi), _r_dc_getdpi (38, dpi) + field_w, _r_dc_getdpi (220, dpi));

	SetRect (&prompt.rect_ok, width - _r_dc_getdpi (28 + 140, dpi), height - _r_dc_getdpi (58, dpi), width - _r_dc_getdpi (28, dpi), height - _r_dc_getdpi (22, dpi));
	SetRect (&prompt.rect_cancel, prompt.rect_ok.left - _r_dc_getdpi (10 + 100, dpi), prompt.rect_ok.top, prompt.rect_ok.left - _r_dc_getdpi (10, dpi), prompt.rect_ok.bottom);

	prompt.hwnd = CreateWindowExW (
		WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
		NW_PROMPT_CLASS,
		title,
		WS_POPUP,
		x,
		y,
		width,
		height,
		hparent,
		NULL,
		hinstance,
		&prompt
	);

	if (!prompt.hwnd)
		goto CleanupExit;

	prompt.hedit1 = CreateWindowExW (0, WC_EDITW, NULL, WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_PASSWORD | ES_AUTOHSCROLL, prompt.rect_edit1.left, prompt.rect_edit1.top, prompt.rect_edit1.right - prompt.rect_edit1.left, prompt.rect_edit1.bottom - prompt.rect_edit1.top, prompt.hwnd, NULL, hinstance, NULL);

	if (is_new)
		prompt.hedit2 = CreateWindowExW (0, WC_EDITW, NULL, WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_PASSWORD | ES_AUTOHSCROLL, prompt.rect_edit2.left, prompt.rect_edit2.top, prompt.rect_edit2.right - prompt.rect_edit2.left, prompt.rect_edit2.bottom - prompt.rect_edit2.top, prompt.hwnd, NULL, hinstance, NULL);

	if (prompt.hedit1)
	{
		SendMessageW (prompt.hedit1, WM_SETFONT, (WPARAM)prompt.hfont, TRUE);
		SendMessageW (prompt.hedit1, EM_LIMITTEXT, 120, 0);
	}

	if (prompt.hedit2)
	{
		SendMessageW (prompt.hedit2, WM_SETFONT, (WPARAM)prompt.hfont, TRUE);
		SendMessageW (prompt.hedit2, EM_LIMITTEXT, 120, 0);
	}

	if (hparent && IsWindowEnabled (hparent))
	{
		is_parentenabled = TRUE;
		EnableWindow (hparent, FALSE);
	}

	ShowWindow (prompt.hwnd, SW_SHOW);
	SetForegroundWindow (prompt.hwnd);

	if (prompt.hedit1)
		SetFocus (prompt.hedit1);

	// local modal loop
	while (!prompt.is_done)
	{
		BOOL result = GetMessageW (&msg, NULL, 0, 0);

		if (result == 0)
		{
			is_quit = TRUE;
			quit_code = msg.wParam;

			break;
		}

		if (result == -1)
			break;

		if (msg.message == WM_KEYDOWN && (msg.hwnd == prompt.hwnd || IsChild (prompt.hwnd, msg.hwnd)))
		{
			if (msg.wParam == VK_RETURN)
			{
				_nw_prompt_submit (&prompt);
				continue;
			}

			if (msg.wParam == VK_ESCAPE)
			{
				prompt.is_done = TRUE;
				continue;
			}

			if (msg.wParam == VK_TAB && prompt.hedit2)
			{
				SetFocus ((GetFocus () == prompt.hedit1) ? prompt.hedit2 : prompt.hedit1);
				continue;
			}
		}

		TranslateMessage (&msg);
		DispatchMessageW (&msg);
	}

	if (is_parentenabled)
		EnableWindow (hparent, TRUE);

	// wipe the edit buffers before the window goes away
	if (prompt.hedit1)
		SetWindowTextW (prompt.hedit1, L"");

	if (prompt.hedit2)
		SetWindowTextW (prompt.hedit2, L"");

	DestroyWindow (prompt.hwnd);

	if (hparent && is_parentenabled)
		SetForegroundWindow (hparent);

CleanupExit:

	if (prompt.hfont)
		DeleteObject (prompt.hfont);

	if (prompt.hfont_title)
		DeleteObject (prompt.hfont_title);

	if (prompt.hfont_small)
		DeleteObject (prompt.hfont_small);

	if (prompt.hbrush_edit)
		DeleteObject (prompt.hbrush_edit);

	if (is_quit)
		PostQuitMessage ((INT)quit_code);

	return prompt.is_ok;
}

BOOLEAN _app_shields_verify (
	_In_opt_ HWND hparent,
	_In_ LPCWSTR reason
)
{
	if (!_app_shields_haspassword ())
		return TRUE;

	return _nw_prompt_run (hparent, L"NapWall is locked", reason, FALSE);
}

VOID _app_shields_changepassword (
	_In_opt_ HWND hparent
)
{
	if (!_app_shields_haspassword ())
	{
		_app_shields_set (hparent, NW_SHIELD_LOCK, TRUE);
		return;
	}

	if (!_app_shields_verify (hparent, L"Enter your current password to change it."))
		return;

	if (_nw_prompt_run (hparent, L"Change password", L"Choose a new password. It replaces the old one right away.", TRUE))
		_app_dashboard_toast (L"Password changed");
}

//
// Toggle
//

VOID _app_shields_set (
	_In_opt_ HWND hparent,
	_In_ ULONG shield_id,
	_In_ BOOLEAN is_enable
)
{
	HWND hmain = nw_main_hwnd ? nw_main_hwnd : _r_app_gethwnd ();
	LONG state;

	if (shield_id >= NW_SHIELD_COUNT)
		return;

	if (_app_shields_isenabled (shield_id) == is_enable)
		return;

	// filtering on/off goes through the main window (confirmation + its own password check)
	if (shield_id == NW_SHIELD_CORE)
	{
		if (hmain && !_wfp_isfiltersapplying ())
			PostMessageW (hmain, WM_COMMAND, MAKEWPARAM (IDM_TRAY_START, 0), 0);

		return;
	}

	// weakening protection requires the password
	if (!is_enable)
	{
		if (!_app_shields_verify (hparent, L"Enter your password to turn this protection off."))
			return;
	}

	switch (shield_id)
	{
		case NW_SHIELD_PANIC:
		{
			_r_config_setboolean (NW_CFG_PANIC, is_enable);

			// lockdown installs the filters even when filtering was off
			_nw_reapply (is_enable);

			MessageBeep (is_enable ? MB_ICONHAND : MB_OK);

			_app_dashboard_toast (is_enable ? L"Panic lockdown engaged \x2014 all traffic is blocked" : L"Lockdown released \x2014 normal rules restored");

			if (hmain)
				_r_tray_popup (hmain, &GUID_TrayIcon, NIIF_WARNING, _r_app_getname (), is_enable ? L"Panic lockdown engaged. All connections are blocked." : L"Lockdown released.");

			break;
		}

		case NW_SHIELD_STEALTH:
		{
			_r_config_setboolean (L"UseStealthMode", is_enable);
			_nw_reapply (FALSE);

			break;
		}

		case NW_SHIELD_BOOT:
		{
			_r_config_setboolean (L"InstallBoottimeFilters", is_enable);
			_nw_reapply (FALSE);

			break;
		}

		case NW_SHIELD_LATERAL:
		{
			_r_config_setboolean (NW_CFG_LATERAL, is_enable);
			_nw_reapply (FALSE);

			break;
		}

		case NW_SHIELD_DNS:
		{
			_r_config_setboolean (NW_CFG_DNS, is_enable);
			_nw_reapply (FALSE);

			break;
		}

		case NW_SHIELD_TELEMETRY:
		{
			state = is_enable ? 2 : 0;

			_r_config_setlong (L"BlocklistSpyState", state);

			if (hmain)
			{
				_r_menu_checkitem (GetMenu (hmain), IDM_BLOCKLIST_SPY_DISABLE, IDM_BLOCKLIST_SPY_BLOCK, MF_BYCOMMAND, IDM_BLOCKLIST_SPY_DISABLE + state);

				_app_ruleblocklistset (hmain, state, -1, -1, TRUE);
			}

			break;
		}

		case NW_SHIELD_WATCHDOG:
		{
			_r_config_setboolean (NW_CFG_WATCHDOG, is_enable);
			break;
		}

		case NW_SHIELD_LOCK:
		{
			if (is_enable)
			{
				if (_nw_prompt_run (hparent, L"Protect NapWall", L"Choose a password. It will be required to turn shields off, disable filtering or exit.", TRUE))
					_app_dashboard_toast (L"Password lock enabled");
			}
			else
			{
				_r_config_setstring (NW_CFG_LOCK, L"");
				_app_dashboard_toast (L"Password lock removed");
			}

			break;
		}
	}
}

//
// Hotkey + watchdog
//

static VOID _nw_watchdog_tick ()
{
	if (_wfp_isfiltersapplying ())
		return;

	if (_wfp_isfiltersinstalled ())
	{
		InterlockedExchange (&nw_intent, TRUE);
		return;
	}

	if (!nw_intent || !_app_shields_isenabled (NW_SHIELD_WATCHDOG))
		return;

	// filters disappeared without the user asking for it: restore them
	InterlockedIncrement (&nw_heals);

	_r_log_v (LOG_LEVEL_WARNING, NULL, L"Watchdog", 0, L"%s", L"Filters were removed externally and have been restored.");

	_nw_reapply (TRUE);

	_app_dashboard_toast (L"Watchdog restored filters that were removed by another program");

	if (nw_main_hwnd)
		_r_tray_popup (nw_main_hwnd, &GUID_TrayIcon, NIIF_WARNING, _r_app_getname (), L"Firewall filters were removed by another program. NapWall restored them.");
}

static LRESULT CALLBACK _nw_msg_wndproc (
	_In_ HWND hwnd,
	_In_ UINT msg,
	_In_ WPARAM wparam,
	_In_ LPARAM lparam
)
{
	switch (msg)
	{
		case WM_HOTKEY:
		{
			if (wparam == NW_HOTKEY_ID)
			{
				HWND hforeground = GetForegroundWindow ();
				DWORD pid = 0;

				// parent the password prompt only to our own windows
				if (hforeground)
					GetWindowThreadProcessId (hforeground, &pid);

				if (pid != GetCurrentProcessId ())
					hforeground = NULL;

				_app_shields_set (hforeground, NW_SHIELD_PANIC, !_app_shields_isenabled (NW_SHIELD_PANIC));
			}

			return 0;
		}

		case WM_TIMER:
		{
			if (wparam == NW_TIMER_WATCHDOG)
				_nw_watchdog_tick ();

			return 0;
		}
	}

	return DefWindowProcW (hwnd, msg, wparam, lparam);
}

VOID _app_shields_initialize (
	_In_ HWND hwnd
)
{
	WNDCLASSEXW wcx = {0};
	HINSTANCE hinstance;

	nw_main_hwnd = hwnd;

	if (nw_msg_hwnd)
		return;

	hinstance = (HINSTANCE)_r_sys_getimagebase ();

	wcx.cbSize = sizeof (wcx);
	wcx.lpfnWndProc = &_nw_msg_wndproc;
	wcx.hInstance = hinstance;
	wcx.lpszClassName = NW_MSG_CLASS;

	RegisterClassExW (&wcx);

	nw_msg_hwnd = CreateWindowExW (0, NW_MSG_CLASS, NULL, 0, 0, 0, 0, 0, HWND_MESSAGE, NULL, hinstance, NULL);

	if (!nw_msg_hwnd)
		return;

	nw_is_hotkey = (BOOLEAN)RegisterHotKey (nw_msg_hwnd, NW_HOTKEY_ID, MOD_CONTROL | MOD_ALT | MOD_SHIFT | MOD_NOREPEAT, 'P');

	if (_wfp_isfiltersinstalled ())
		InterlockedExchange (&nw_intent, TRUE);

	SetTimer (nw_msg_hwnd, NW_TIMER_WATCHDOG, NW_WATCHDOG_MS, NULL);
}

VOID _app_shields_uninitialize ()
{
	if (!nw_msg_hwnd)
		return;

	KillTimer (nw_msg_hwnd, NW_TIMER_WATCHDOG);

	if (nw_is_hotkey)
		UnregisterHotKey (nw_msg_hwnd, NW_HOTKEY_ID);

	DestroyWindow (nw_msg_hwnd);

	nw_msg_hwnd = NULL;
	nw_is_hotkey = FALSE;
}
