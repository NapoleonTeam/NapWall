// NapWall - protection shields engine

#pragma once

// main.c
BOOLEAN _app_changefilters (
	_In_ HWND hwnd,
	_In_ BOOLEAN is_install,
	_In_ BOOLEAN is_forced
);

// panic hotkey: Ctrl + Alt + Shift + P
#define NW_PANIC_HOTKEY_TEXT L"Ctrl+Alt+Shift+P"

// start hotkey listener and watchdog (main window must exist)
VOID _app_shields_initialize (
	_In_ HWND hwnd
);

VOID _app_shields_uninitialize ();

BOOLEAN _app_shields_isenabled (
	_In_ ULONG shield_id
);

// toggle a shield, asks for the password before weakening protection
VOID _app_shields_set (
	_In_opt_ HWND hparent,
	_In_ ULONG shield_id,
	_In_ BOOLEAN is_enable
);

// 0..100
ULONG _app_shields_getscore ();

ULONG _app_shields_gethealcount ();

// called inside the filters transaction (from _wfp_create2filters)
VOID _app_shields_createfilters (
	_In_ HANDLE engine_handle,
	_Inout_ PR_ARRAY guids
);

// the user switched filtering off on purpose (watchdog must not undo it)
VOID _app_shields_onuserdisable ();

BOOLEAN _app_shields_haspassword ();

// TRUE when no password is set or the user entered the right one
BOOLEAN _app_shields_verify (
	_In_opt_ HWND hparent,
	_In_ LPCWSTR reason
);

// asks for the current password, then a new one (sets one when none exists)
VOID _app_shields_changepassword (
	_In_opt_ HWND hparent
);
