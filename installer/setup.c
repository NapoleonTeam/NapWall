// NapWall setup - installs NapWall to Program Files, adds desktop and Start menu shortcuts,
// registers an uninstaller in Settings > Apps. Also acts as the uninstaller (/uninstall).
// Copyright (c) 2026 NAPLEON. GPL-3.0.

#define WIN32_LEAN_AND_MEAN
#define COBJMACROS
#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <tlhelp32.h>
#include <dwmapi.h>
#include <stdio.h>

#define IDI_SETUP 1
#define IDR_APP 201
#define IDR_LICENSE 202

#define APP_NAME L"NapWall"
#define APP_EXE L"NapWall.exe"
#define APP_VERSION L"1.0.0"
#define APP_PUBLISHER L"NAPLEON"
#define UNINSTALL_KEY L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\NapWall"

#define CLR_BG RGB (0x0B, 0x0A, 0x0C)
#define CLR_SURFACE RGB (0x14, 0x13, 0x16)
#define CLR_BORDER RGB (0x23, 0x20, 0x26)
#define CLR_INK RGB (0xF2, 0xEF, 0xF1)
#define CLR_INK2 RGB (0xA3, 0x9C, 0xA5)
#define CLR_INK3 RGB (0x8A, 0x83, 0x8C)
#define CLR_CRIMSON RGB (0xE5, 0x29, 0x3B)
#define CLR_CRIMSON_HOT RGB (0xFF, 0x47, 0x57)
#define CLR_MINT RGB (0x3F, 0xD0, 0x8F)
#define CLR_HOVER RGB (0x1C, 0x18, 0x1C)

enum { ST_READY, ST_WORKING, ST_DONE, ST_FAILED };
enum { HOT_NONE, HOT_PRIMARY, HOT_SECONDARY, HOT_CLOSE };

static HINSTANCE g_inst;
static HWND g_hwnd;
static int g_state = ST_READY;
static int g_hot = HOT_NONE;
static int g_progress = 0;
static WCHAR g_status[256] = L"";
static WCHAR g_dir[MAX_PATH];
static HICON g_icon;
static UINT g_dpi = 96;
static BOOL g_maintain = FALSE; // already installed: offer repair / uninstall
static int g_action = 0; // 0 install, 1 repair, 2 uninstall
static BOOL g_removed = FALSE;

static int Px (int v) { return MulDiv (v, g_dpi, 96); }

//
// helpers
//

static BOOL WriteResource (int id, LPCWSTR path)
{
	HRSRC res = FindResourceW (g_inst, MAKEINTRESOURCEW (id), RT_RCDATA);
	HGLOBAL data;
	DWORD size, written = 0;
	HANDLE file;
	BOOL ok;

	if (!res || !(data = LoadResource (g_inst, res)))
		return FALSE;

	size = SizeofResource (g_inst, res);
	file = CreateFileW (path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);

	if (file == INVALID_HANDLE_VALUE)
		return FALSE;

	ok = WriteFile (file, LockResource (data), size, &written, NULL) && written == size;
	CloseHandle (file);

	return ok;
}

// closes every running NapWall.exe (the firewall keeps its filters while it is closed)
static void CloseRunningApp (void)
{
	HANDLE snap = CreateToolhelp32Snapshot (TH32CS_SNAPPROCESS, 0);
	PROCESSENTRY32W pe = {sizeof (pe)};
	DWORD self = GetCurrentProcessId ();

	if (snap == INVALID_HANDLE_VALUE)
		return;

	if (Process32FirstW (snap, &pe))
	{
		do
		{
			if (pe.th32ProcessID != self && (!_wcsicmp (pe.szExeFile, APP_EXE) || !_wcsicmp (pe.szExeFile, L"NapWall.old.exe")))
			{
				HANDLE process = OpenProcess (PROCESS_TERMINATE | SYNCHRONIZE, FALSE, pe.th32ProcessID);

				if (process)
				{
					TerminateProcess (process, 0);
					WaitForSingleObject (process, 5000);
					CloseHandle (process);
				}
			}
		}
		while (Process32NextW (snap, &pe));
	}

	CloseHandle (snap);
}

static BOOL KnownPath (REFKNOWNFOLDERID id, LPCWSTR tail, LPWSTR out)
{
	PWSTR base = NULL;

	if (FAILED (SHGetKnownFolderPath (id, KF_FLAG_CREATE, NULL, &base)))
		return FALSE;

	swprintf_s (out, MAX_PATH, L"%s%s", base, tail);
	CoTaskMemFree (base);

	return TRUE;
}

static BOOL MakeShortcut (LPCWSTR link_path, LPCWSTR target, LPCWSTR dir, LPCWSTR description)
{
	IShellLinkW *link = NULL;
	IPersistFile *file = NULL;
	BOOL ok = FALSE;

	if (FAILED (CoCreateInstance (&CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER, &IID_IShellLinkW, (void **)&link)))
		return FALSE;

	IShellLinkW_SetPath (link, target);
	IShellLinkW_SetWorkingDirectory (link, dir);
	IShellLinkW_SetDescription (link, description);
	IShellLinkW_SetIconLocation (link, target, 0);

	if (SUCCEEDED (IShellLinkW_QueryInterface (link, &IID_IPersistFile, (void **)&file)))
	{
		ok = SUCCEEDED (IPersistFile_Save (file, link_path, TRUE));
		IPersistFile_Release (file);
	}

	IShellLinkW_Release (link);

	return ok;
}

static void RegString (HKEY key, LPCWSTR name, LPCWSTR value)
{
	RegSetValueExW (key, name, 0, REG_SZ, (const BYTE *)value, (DWORD)((wcslen (value) + 1) * sizeof (WCHAR)));
}

static void RegDword (HKEY key, LPCWSTR name, DWORD value)
{
	RegSetValueExW (key, name, 0, REG_DWORD, (const BYTE *)&value, sizeof (value));
}

static DWORD RunAndWait (LPCWSTR exe, LPCWSTR args, DWORD timeout)
{
	WCHAR cmd[1024];
	STARTUPINFOW si = {sizeof (si)};
	PROCESS_INFORMATION pi = {0};
	DWORD code = (DWORD)-1;

	swprintf_s (cmd, _countof (cmd), L"\"%s\" %s", exe, args);

	if (!CreateProcessW (NULL, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi))
		return code;

	WaitForSingleObject (pi.hProcess, timeout);
	GetExitCodeProcess (pi.hProcess, &code);
	CloseHandle (pi.hThread);
	CloseHandle (pi.hProcess);

	return code;
}

// keeps rules from an older simplewall based setup
static void MigrateProfile (void)
{
	WCHAR old_dir[MAX_PATH], new_dir[MAX_PATH], from[MAX_PATH], to[MAX_PATH];

	if (!KnownPath (&FOLDERID_RoamingAppData, L"\\Henry++\\simplewall", old_dir))
		return;

	if (!KnownPath (&FOLDERID_RoamingAppData, L"\\NAPLEON\\NapWall", new_dir))
		return;

	swprintf_s (from, MAX_PATH, L"%s\\profile.xml", old_dir);
	swprintf_s (to, MAX_PATH, L"%s\\profile.xml", new_dir);

	if (GetFileAttributesW (from) == INVALID_FILE_ATTRIBUTES || GetFileAttributesW (to) != INVALID_FILE_ATTRIBUTES)
		return;

	SHCreateDirectoryExW (NULL, new_dir, NULL);
	CopyFileW (from, to, TRUE);
}

static void SetStatus (LPCWSTR text, int progress)
{
	wcscpy_s (g_status, _countof (g_status), text);
	g_progress = progress;

	if (g_hwnd)
	{
		InvalidateRect (g_hwnd, NULL, FALSE);
		UpdateWindow (g_hwnd);
	}
}

//
// install
//

static BOOL Install (void)
{
	WCHAR path[MAX_PATH], self[MAX_PATH], link[MAX_PATH], icon[MAX_PATH + 4], uninstall[MAX_PATH + 16];
	HKEY key;

	SetStatus (L"Closing NapWall if it is running\x2026", 10);
	CloseRunningApp ();

	SetStatus (L"Copying files\x2026", 30);
	SHCreateDirectoryExW (NULL, g_dir, NULL);

	swprintf_s (path, MAX_PATH, L"%s\\%s", g_dir, APP_EXE);

	if (!WriteResource (IDR_APP, path))
	{
		SetStatus (L"Could not write NapWall.exe. Close NapWall and try again.", 0);
		return FALSE;
	}

	swprintf_s (link, MAX_PATH, L"%s\\License.txt", g_dir);
	WriteResource (IDR_LICENSE, link);

	GetModuleFileNameW (NULL, self, MAX_PATH);
	swprintf_s (link, MAX_PATH, L"%s\\Uninstall.exe", g_dir);

	if (_wcsicmp (self, link))
		CopyFileW (self, link, FALSE);

	SetStatus (L"Keeping your existing rules\x2026", 55);
	MigrateProfile ();

	SetStatus (L"Adding shortcuts\x2026", 70);

	if (KnownPath (&FOLDERID_PublicDesktop, L"\\NapWall.lnk", link))
		MakeShortcut (link, path, g_dir, L"NapWall firewall");

	if (KnownPath (&FOLDERID_CommonPrograms, L"\\NapWall.lnk", link))
		MakeShortcut (link, path, g_dir, L"NapWall firewall");

	SHChangeNotify (SHCNE_ASSOCCHANGED, SHCNF_IDLIST, NULL, NULL);

	SetStatus (L"Registering in Settings > Apps\x2026", 85);

	if (RegCreateKeyExW (HKEY_LOCAL_MACHINE, UNINSTALL_KEY, 0, NULL, 0, KEY_WRITE | KEY_WOW64_64KEY, NULL, &key, NULL) == ERROR_SUCCESS)
	{
		swprintf_s (icon, _countof (icon), L"%s,0", path);
		swprintf_s (uninstall, _countof (uninstall), L"\"%s\\Uninstall.exe\" /uninstall", g_dir);

		RegString (key, L"DisplayName", APP_NAME);
		RegString (key, L"DisplayVersion", APP_VERSION);
		RegString (key, L"Publisher", APP_PUBLISHER);
		RegString (key, L"DisplayIcon", icon);
		RegString (key, L"InstallLocation", g_dir);
		RegString (key, L"UninstallString", uninstall);
		swprintf_s (uninstall, _countof (uninstall), L"\"%s\\Uninstall.exe\"", g_dir);
		RegString (key, L"ModifyPath", uninstall);
		RegDword (key, L"NoModify", 0);
		RegDword (key, L"NoRepair", 1);
		RegDword (key, L"EstimatedSize", 1400);

		RegCloseKey (key);
	}

	SetStatus (g_action == 1 ? L"Repaired. Files and shortcuts are back in place." : L"NapWall is installed. There is a shortcut on your desktop.", 100);

	return TRUE;
}

static void LaunchApp (void)
{
	WCHAR path[MAX_PATH];

	swprintf_s (path, MAX_PATH, L"%s\\%s", g_dir, APP_EXE);
	ShellExecuteW (NULL, L"open", path, NULL, g_dir, SW_SHOWNORMAL);
}

//
// uninstall
//

// install folder from the registry; TRUE when NapWall.exe is really there
static BOOL ReadInstallDir (LPWSTR dir)
{
	WCHAR path[MAX_PATH];
	DWORD type = 0, size = MAX_PATH * sizeof (WCHAR);
	HKEY key;

	dir[0] = 0;

	if (RegOpenKeyExW (HKEY_LOCAL_MACHINE, UNINSTALL_KEY, 0, KEY_READ | KEY_WOW64_64KEY, &key) == ERROR_SUCCESS)
	{
		if (RegQueryValueExW (key, L"InstallLocation", NULL, &type, (BYTE *)dir, &size) != ERROR_SUCCESS || type != REG_SZ)
			dir[0] = 0;

		RegCloseKey (key);
	}

	if (!dir[0])
		return FALSE;

	swprintf_s (path, MAX_PATH, L"%s\\%s", dir, APP_EXE);

	return GetFileAttributesW (path) != INVALID_FILE_ATTRIBUTES;
}

static void RemoveApp (LPCWSTR dir)
{
	WCHAR path[MAX_PATH], cmd[MAX_PATH * 2];
	HKEY key;

	swprintf_s (path, MAX_PATH, L"%s\\%s", dir, APP_EXE);

	SetStatus (L"Closing NapWall\x2026", 10);
	CloseRunningApp ();

	// remove the firewall filters
	SetStatus (L"Removing firewall rules\x2026", 30);

	if (GetFileAttributesW (path) != INVALID_FILE_ATTRIBUTES)
		RunAndWait (path, L"-uninstall", 60000);

	SetStatus (L"Removing startup entries\x2026", 55);
	RunAndWait (L"C:\\Windows\\System32\\schtasks.exe", L"/delete /tn napwallTask /f", 10000);

	if (RegOpenKeyExW (HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0, KEY_WRITE, &key) == ERROR_SUCCESS)
	{
		RegDeleteValueW (key, APP_NAME);
		RegCloseKey (key);
	}

	SetStatus (L"Removing shortcuts\x2026", 75);

	if (KnownPath (&FOLDERID_PublicDesktop, L"\\NapWall.lnk", path))
		DeleteFileW (path);

	if (KnownPath (&FOLDERID_CommonPrograms, L"\\NapWall.lnk", path))
		DeleteFileW (path);

	if (KnownPath (&FOLDERID_Desktop, L"\\NapWall.lnk", path))
		DeleteFileW (path);

	RegDeleteKeyExW (HKEY_LOCAL_MACHINE, UNINSTALL_KEY, KEY_WOW64_64KEY, 0);

	SHChangeNotify (SHCNE_ASSOCCHANGED, SHCNF_IDLIST, NULL, NULL);

	// the folder (and Uninstall.exe, if that is us) go away once this process exits
	swprintf_s (cmd, _countof (cmd), L"/c ping -n 3 127.0.0.1 >nul & rmdir /s /q \"%s\"", dir);
	ShellExecuteW (NULL, L"open", L"C:\\Windows\\System32\\cmd.exe", cmd, NULL, SW_HIDE);

	SetStatus (L"Removed. Your settings stay in AppData\\Roaming\\NAPLEON.", 100);
}

static BOOL ConfirmRemove (HWND owner)
{
	return MessageBoxW (owner, L"Remove NapWall from this PC?\n\nIts firewall rules are removed too, so programs go back to normal internet access.", L"Uninstall NapWall", MB_YESNO | MB_ICONQUESTION) == IDYES;
}

// "Uninstall.exe /uninstall" from Settings > Apps
static int Uninstall (void)
{
	WCHAR dir[MAX_PATH];

	if (!ReadInstallDir (dir) && !dir[0])
		wcscpy_s (dir, MAX_PATH, g_dir);

	if (!ConfirmRemove (NULL))
		return 1;

	RemoveApp (dir);

	MessageBoxW (NULL, L"NapWall was removed.\n\nYour settings stay in AppData\\Roaming\\NAPLEON in case you install it again.", L"Uninstall NapWall", MB_OK | MB_ICONINFORMATION);

	return 0;
}

//
// window
//

static HFONT Font (int size, int weight, LPCWSTR face)
{
	return CreateFontW (-Px (size), 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, face);
}

static void FillRoundRect (HDC hdc, RECT *r, int radius, COLORREF fill, COLORREF line)
{
	HBRUSH brush = CreateSolidBrush (fill);
	HPEN pen = CreatePen (PS_SOLID, 1, line);
	HGDIOBJ ob = SelectObject (hdc, brush), op = SelectObject (hdc, pen);

	RoundRect (hdc, r->left, r->top, r->right, r->bottom, radius, radius);

	SelectObject (hdc, ob);
	SelectObject (hdc, op);
	DeleteObject (brush);
	DeleteObject (pen);
}

static void Text (HDC hdc, LPCWSTR text, RECT *r, HFONT font, COLORREF color, UINT flags)
{
	HGDIOBJ old = SelectObject (hdc, font);

	SetTextColor (hdc, color);
	DrawTextW (hdc, text, -1, r, flags | DT_NOPREFIX);
	SelectObject (hdc, old);
}

static void GetButtons (RECT *client, RECT *primary, RECT *secondary)
{
	int bh = Px (40), y = client->bottom - Px (28) - bh;

	SetRect (primary, client->right - Px (28) - Px (150), y, client->right - Px (28), y + bh);
	SetRect (secondary, primary->left - Px (10) - Px (110), y, primary->left - Px (10), y + bh);
}

static void Paint (HWND hwnd, HDC target)
{
	RECT client, r, primary, secondary, closebox;
	HDC hdc;
	HBITMAP bmp;
	HGDIOBJ oldbmp;
	HBRUSH bg;
	HFONT title, body, font_small, button, mono;
	LPCWSTR primary_label = L"Install", secondary_label = L"Cancel";

	GetClientRect (hwnd, &client);

	hdc = CreateCompatibleDC (target);
	bmp = CreateCompatibleBitmap (target, client.right, client.bottom);
	oldbmp = SelectObject (hdc, bmp);

	bg = CreateSolidBrush (CLR_BG);
	FillRect (hdc, &client, bg);
	DeleteObject (bg);

	SetBkMode (hdc, TRANSPARENT);

	title = Font (26, FW_SEMIBOLD, L"Segoe UI Semibold");
	body = Font (14, FW_NORMAL, L"Segoe UI");
	font_small = Font (12, FW_NORMAL, L"Segoe UI");
	button = Font (14, FW_SEMIBOLD, L"Segoe UI Semibold");
	mono = Font (12, FW_NORMAL, L"Consolas");

	// top accent
	SetRect (&r, 0, 0, client.right, Px (3));
	bg = CreateSolidBrush (CLR_CRIMSON);
	FillRect (hdc, &r, bg);
	DeleteObject (bg);

	// close
	SetRect (&closebox, client.right - Px (46), Px (3), client.right, Px (40));

	if (g_hot == HOT_CLOSE && g_state != ST_WORKING)
	{
		bg = CreateSolidBrush (RGB (0xC4, 0x20, 0x2F));
		FillRect (hdc, &closebox, bg);
		DeleteObject (bg);
	}

	Text (hdc, L"\x2715", &closebox, body, g_state == ST_WORKING ? CLR_INK3 : CLR_INK2, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

	// header
	DrawIconEx (hdc, Px (32), Px (40), g_icon, Px (56), Px (56), 0, NULL, DI_NORMAL);

	SetRect (&r, Px (104), Px (40), client.right - Px (32), Px (76));
	{
		LPCWSTR heading = L"Install NapWall";

		if (g_state == ST_DONE)
			heading = (g_action == 2) ? L"NapWall was removed" : (g_action == 1 ? L"NapWall is repaired" : L"NapWall is ready");
		else if (g_maintain)
			heading = L"NapWall is installed";

		Text (hdc, heading, &r, title, CLR_INK, DT_LEFT | DT_SINGLELINE | DT_VCENTER);
	}

	SetRect (&r, Px (104), Px (76), client.right - Px (32), Px (98));
	Text (hdc, g_maintain ? L"Repair puts back missing files and shortcuts. Uninstall removes it." : L"Firewall with shields, a live network map and a password lock.", &r, body, CLR_INK2, DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);

	// details card
	SetRect (&r, Px (32), Px (122), client.right - Px (32), Px (122) + Px (104));
	FillRoundRect (hdc, &r, Px (14), CLR_SURFACE, CLR_BORDER);

	{
		RECT k, v;
		LPCWSTR keys[] = {L"Folder", L"Shortcuts", L"Version"};
		WCHAR values[3][MAX_PATH];
		int i;

		wcscpy_s (values[0], MAX_PATH, g_dir);
		wcscpy_s (values[1], MAX_PATH, L"Desktop and Start menu");
		swprintf_s (values[2], MAX_PATH, L"%s \x00B7 %s", APP_VERSION, APP_PUBLISHER);

		for (i = 0; i < 3; i++)
		{
			int y = r.top + Px (14) + Px (26) * i;

			SetRect (&k, r.left + Px (18), y, r.left + Px (120), y + Px (24));
			SetRect (&v, r.left + Px (120), y, r.right - Px (18), y + Px (24));

			Text (hdc, keys[i], &k, font_small, CLR_INK3, DT_LEFT | DT_SINGLELINE | DT_VCENTER);
			Text (hdc, values[i], &v, i == 0 ? mono : font_small, CLR_INK, DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_PATH_ELLIPSIS);
		}
	}

	// progress + status
	{
		int y = Px (122) + Px (104) + Px (20);
		RECT track, fill;
		COLORREF status_color = (g_state == ST_FAILED) ? CLR_CRIMSON_HOT : (g_state == ST_DONE ? CLR_MINT : CLR_INK2);

		if (g_state == ST_WORKING || g_state == ST_DONE)
		{
			SetRect (&track, Px (32), y, client.right - Px (32), y + Px (4));
			bg = CreateSolidBrush (RGB (0x26, 0x22, 0x2A));
			FillRect (hdc, &track, bg);
			DeleteObject (bg);

			fill = track;
			fill.right = track.left + (track.right - track.left) * g_progress / 100;
			bg = CreateSolidBrush (g_state == ST_DONE ? CLR_MINT : CLR_CRIMSON);
			FillRect (hdc, &fill, bg);
			DeleteObject (bg);
		}

		SetRect (&r, Px (32), y + Px (10), client.right - Px (32), y + Px (34));
		Text (hdc, g_status[0] ? g_status : (g_maintain ? L"Your rules and settings are kept either way." : L"Needs about 2 MB. Your existing rules are kept."), &r, font_small, g_status[0] ? status_color : CLR_INK3, DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
	}

	// buttons
	GetButtons (&client, &primary, &secondary);

	if (g_maintain && g_state == ST_READY)
	{
		primary_label = L"Repair";
		secondary_label = L"Uninstall";
	}

	if (g_state == ST_DONE)
	{
		primary_label = g_removed ? L"Close" : L"Open NapWall";
		secondary_label = L"Close";
	}
	else if (g_state == ST_FAILED)
	{
		primary_label = L"Try again";
		secondary_label = L"Close";
	}

	if (g_state != ST_WORKING && !g_removed)
	{
		BOOL is_remove = (g_maintain && g_state == ST_READY);

		FillRoundRect (hdc, &secondary, Px (10), g_hot == HOT_SECONDARY ? CLR_HOVER : CLR_BG, is_remove ? RGB (0x5A, 0x1A, 0x22) : RGB (0x3A, 0x34, 0x39));
		Text (hdc, secondary_label, &secondary, button, is_remove ? CLR_CRIMSON_HOT : CLR_INK, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
	}

	FillRoundRect (hdc, &primary, Px (10), g_state == ST_WORKING ? RGB (0x5A, 0x1A, 0x22) : (g_hot == HOT_PRIMARY ? CLR_CRIMSON_HOT : CLR_CRIMSON), CLR_BG);
	Text (hdc, g_state == ST_WORKING ? (g_action == 2 ? L"Removing\x2026" : (g_action == 1 ? L"Repairing\x2026" : L"Installing\x2026")) : primary_label, &primary, button, RGB (0xFF, 0xFF, 0xFF), DT_CENTER | DT_VCENTER | DT_SINGLELINE);

	BitBlt (target, 0, 0, client.right, client.bottom, hdc, 0, 0, SRCCOPY);

	SelectObject (hdc, oldbmp);
	DeleteObject (bmp);
	DeleteDC (hdc);

	DeleteObject (title);
	DeleteObject (body);
	DeleteObject (font_small);
	DeleteObject (button);
	DeleteObject (mono);
}

static int HitTest (HWND hwnd, int x, int y)
{
	RECT client, primary, secondary, closebox;
	POINT pt = {x, y};

	GetClientRect (hwnd, &client);
	GetButtons (&client, &primary, &secondary);
	SetRect (&closebox, client.right - Px (46), Px (3), client.right, Px (40));

	if (PtInRect (&primary, pt))
		return HOT_PRIMARY;

	if (g_state != ST_WORKING && !g_removed && PtInRect (&secondary, pt))
		return HOT_SECONDARY;

	if (PtInRect (&closebox, pt))
		return HOT_CLOSE;

	return HOT_NONE;
}

static LRESULT CALLBACK WndProc (HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam)
{
	switch (msg)
	{
		case WM_PAINT:
		{
			PAINTSTRUCT ps;
			HDC hdc = BeginPaint (hwnd, &ps);

			Paint (hwnd, hdc);
			EndPaint (hwnd, &ps);

			return 0;
		}

		case WM_ERASEBKGND:
			return 1;

		case WM_NCHITTEST:
		{
			POINT pt = {GET_X_LPARAM (lparam), GET_Y_LPARAM (lparam)};

			ScreenToClient (hwnd, &pt);

			if (HitTest (hwnd, pt.x, pt.y) == HOT_NONE)
				return HTCAPTION;

			return HTCLIENT;
		}

		case WM_MOUSEMOVE:
		{
			int hot = HitTest (hwnd, GET_X_LPARAM (lparam), GET_Y_LPARAM (lparam));
			TRACKMOUSEEVENT tme = {sizeof (tme), TME_LEAVE, hwnd, 0};

			TrackMouseEvent (&tme);

			if (hot != g_hot)
			{
				g_hot = hot;
				InvalidateRect (hwnd, NULL, FALSE);
			}

			return 0;
		}

		case WM_MOUSELEAVE:
		{
			g_hot = HOT_NONE;
			InvalidateRect (hwnd, NULL, FALSE);
			return 0;
		}

		case WM_SETCURSOR:
		{
			if (LOWORD (lparam) == HTCLIENT && g_hot != HOT_NONE && g_state != ST_WORKING)
			{
				SetCursor (LoadCursor (NULL, IDC_HAND));
				return TRUE;
			}

			break;
		}

		case WM_LBUTTONUP:
		{
			int hot = HitTest (hwnd, GET_X_LPARAM (lparam), GET_Y_LPARAM (lparam));

			if (g_state == ST_WORKING)
				return 0;

			if (hot == HOT_SECONDARY && g_maintain && g_state == ST_READY)
			{
				// uninstall
				if (!ConfirmRemove (hwnd))
					return 0;

				g_action = 2;
				g_state = ST_WORKING;
				g_hot = HOT_NONE;
				SetCursor (LoadCursor (NULL, IDC_WAIT));

				RemoveApp (g_dir);

				g_removed = TRUE;
				g_state = ST_DONE;

				SetCursor (LoadCursor (NULL, IDC_ARROW));
				InvalidateRect (hwnd, NULL, FALSE);
			}
			else if (hot == HOT_CLOSE || hot == HOT_SECONDARY)
			{
				DestroyWindow (hwnd);
			}
			else if (hot == HOT_PRIMARY)
			{
				if (g_state == ST_DONE)
				{
					if (!g_removed)
						LaunchApp ();

					DestroyWindow (hwnd);
				}
				else
				{
					if (g_state == ST_READY)
						g_action = g_maintain ? 1 : 0;

					g_state = ST_WORKING;
					g_hot = HOT_NONE;
					SetCursor (LoadCursor (NULL, IDC_WAIT));

					if (g_action == 2)
					{
						RemoveApp (g_dir);
						g_removed = TRUE;
						g_state = ST_DONE;
					}
					else
					{
						g_state = Install () ? ST_DONE : ST_FAILED;
					}

					SetCursor (LoadCursor (NULL, IDC_ARROW));
					InvalidateRect (hwnd, NULL, FALSE);
				}
			}

			return 0;
		}

		case WM_KEYDOWN:
		{
			if (wparam == VK_ESCAPE && g_state != ST_WORKING)
				DestroyWindow (hwnd);

			return 0;
		}

		case WM_DESTROY:
			PostQuitMessage (0);
			return 0;
	}

	return DefWindowProcW (hwnd, msg, wparam, lparam);
}

int WINAPI wWinMain (HINSTANCE inst, HINSTANCE prev, PWSTR cmdline, int show)
{
	WNDCLASSEXW wc = {sizeof (wc)};
	MSG msg;
	int w, h, x, y;
	RECT work;

	(void)prev;
	(void)show;

	g_inst = inst;

	SetProcessDpiAwarenessContext (DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
	CoInitializeEx (NULL, COINIT_APARTMENTTHREADED);

	if (!KnownPath (&FOLDERID_ProgramFiles, L"\\NapWall", g_dir))
		wcscpy_s (g_dir, MAX_PATH, L"C:\\Program Files\\NapWall");

	if (cmdline && wcsstr (cmdline, L"/uninstall"))
	{
		int code = Uninstall ();

		CoUninitialize ();
		return code;
	}

	// already installed: the same window offers repair and uninstall
	{
		WCHAR installed[MAX_PATH];

		if (ReadInstallDir (installed))
		{
			wcscpy_s (g_dir, MAX_PATH, installed);
			g_maintain = TRUE;
		}
	}

	g_dpi = GetDpiForSystem ();
	g_icon = (HICON)LoadImageW (inst, MAKEINTRESOURCEW (IDI_SETUP), IMAGE_ICON, Px (56), Px (56), LR_DEFAULTCOLOR);

	wc.lpfnWndProc = WndProc;
	wc.hInstance = inst;
	wc.hCursor = LoadCursor (NULL, IDC_ARROW);
	wc.hIcon = LoadIconW (inst, MAKEINTRESOURCEW (IDI_SETUP));
	wc.lpszClassName = L"NapWallSetup";
	wc.style = CS_DROPSHADOW;

	RegisterClassExW (&wc);

	w = Px (560);
	h = Px (360);

	SystemParametersInfoW (SPI_GETWORKAREA, 0, &work, 0);
	x = work.left + (work.right - work.left - w) / 2;
	y = work.top + (work.bottom - work.top - h) / 2;

	g_hwnd = CreateWindowExW (WS_EX_APPWINDOW, wc.lpszClassName, g_maintain ? L"NapWall Setup - Repair or uninstall" : L"NapWall Setup", WS_POPUP | WS_MINIMIZEBOX | WS_SYSMENU, x, y, w, h, NULL, NULL, inst, NULL);

	{
		BOOL dark = TRUE;
		DwmSetWindowAttribute (g_hwnd, 20, &dark, sizeof (dark));
	}

	ShowWindow (g_hwnd, SW_SHOW);
	UpdateWindow (g_hwnd);

	while (GetMessageW (&msg, NULL, 0, 0) > 0)
	{
		TranslateMessage (&msg);
		DispatchMessageW (&msg);
	}

	CoUninitialize ();

	return 0;
}
