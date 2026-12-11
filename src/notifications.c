// NapWall (NAPLEON WALL) - based on simplewall
// Copyright (c) 2026 NAPLEON (NapWall changes)
// Copyright (c) 2016-2024 Henry++ (simplewall, GPL-3.0)

#include "global.h"

_Ret_maybenull_
HWND _app_notify_getwindow (
	_In_opt_ PITEM_LOG ptr_log
)
{
	HWND current_hwnd;
	HWND new_hwnd;

	current_hwnd = _InterlockedCompareExchangePointer (&config.hnotification, NULL, NULL);

	if (current_hwnd)
	{
		if (ptr_log)
			_app_notify_show (current_hwnd, ptr_log);

		return current_hwnd;
	}

	if (!ptr_log)
		return NULL;

	new_hwnd = _r_wnd_createwindow (_r_sys_getimagebase (), MAKEINTRESOURCE (IDD_NOTIFICATION), NULL, &NotificationProc, ptr_log);

	_r_sys_waitforsingleobject (config.hnotify_evt, 2000);

	current_hwnd = _InterlockedCompareExchangePointer (&config.hnotification, NULL, NULL);

	return current_hwnd;
}

_Ret_maybenull_
PNOTIFY_CONTEXT _app_notify_getcontext (
	_In_ HWND hwnd
)
{
	PNOTIFY_CONTEXT context;

	context = _r_wnd_getcontext (hwnd, SHORT_MAX);

	return context;
}

VOID _app_notify_setcontext (
	_In_ HWND hwnd,
	_In_opt_ PNOTIFY_CONTEXT context
)
{
	if (context)
		context->hwnd = hwnd;

	if (context)
	{
		_r_wnd_setcontext (hwnd, SHORT_MAX, context);
	}
	else
	{
		_r_wnd_removecontext (hwnd, SHORT_MAX);
	}
}

BOOLEAN _app_notify_command (
	_In_ HWND hwnd,
	_In_ INT button_id,
	_In_opt_ LONG64 seconds
)
{
	PITEM_APP ptr_app;
	PR_LIST rules;
	HANDLE hengine;
	ULONG_PTR app_hash;

	app_hash = _app_notify_getapp_id (hwnd);
	ptr_app = _app_getappitem (app_hash);

	if (!ptr_app)
		return FALSE;

	_app_notify_freeobject (hwnd, ptr_app);

	rules = _r_obj_createlist (NULL);

	if (button_id == IDC_ALLOW_BTN || button_id == IDC_BLOCK_BTN)
	{
		ptr_app->is_enabled = (button_id == IDC_ALLOW_BTN);
		ptr_app->is_silent = (button_id == IDC_BLOCK_BTN);

		if (ptr_app->is_enabled && seconds)
		{
			_app_timer_set (_r_app_gethwnd (), ptr_app, seconds);
		}
		else
		{
			_app_listview_updateitemby_param (_r_app_gethwnd (), app_hash, TRUE);
		}

		_r_obj_addlistitem (rules, ptr_app);
	}
	else if (button_id == IDC_NEXT_BTN)
	{
		// NOTHING!
	}
	else if (button_id == IDM_DISABLENOTIFICATIONS)
	{
		ptr_app->is_silent = TRUE;
	}

	ptr_app->last_notify = _r_unixtime_now ();

	if (rules->count)
	{
		if (_wfp_isfiltersinstalled ())
		{
			hengine = _wfp_getenginehandle ();

			_wfp_create3filters (hengine, rules, DBG_ARG, FALSE);
		}
	}

	_app_listview_updateby_id (_r_app_gethwnd (), ptr_app->type, PR_UPDATE_TYPE);

	_r_obj_dereference (ptr_app);
	_r_obj_dereference (rules);

	_app_profile_save (hwnd);

	return TRUE;
}

BOOLEAN _app_notify_addobject (
	_In_ HWND hwnd,
	_In_ PITEM_LOG ptr_log,
	_Inout_ PITEM_APP ptr_app
)
{
	LONG64 current_time;
	LONG64 notification_timeout;

	current_time = _r_unixtime_now ();
	notification_timeout = _r_config_getlong64 (L"NotificationsTimeout", NOTIFY_TIMEOUT_DEFAULT);

	// check for last display time
	if (notification_timeout && ((current_time - ptr_app->last_notify) <= notification_timeout))
		return FALSE;

	ptr_app->last_notify = current_time;

	_r_obj_swapreference (&ptr_app->notification, ptr_log);

	if (_r_wnd_sendmessage (hwnd, 0, WM_NOTIFICATION, 0, (LPARAM)ptr_app->notification))
	{
		if (_r_config_getboolean (L"IsNotificationsSound", TRUE))
		{
			if (!_r_config_getboolean (L"IsNotificationsFullscreenSilentMode", TRUE) || !_r_wnd_isfullscreenmode ())
				_app_notify_playsound ();
		}

		return TRUE;
	}

	return FALSE;
}

VOID _app_notify_freeobject (
	_In_opt_ HWND hwnd,
	_Inout_ PITEM_APP ptr_app
)
{
	ULONG_PTR app_hash;

	if (!hwnd)
		hwnd = _app_notify_getwindow (NULL);

	if (ptr_app->notification)
		_r_obj_clearreference (&ptr_app->notification);

	if (!hwnd)
		return;

	app_hash = _app_notify_getnextapp_id (hwnd);

	if (app_hash)
	{
		_app_notify_refresh (hwnd);
	}
	else
	{
		DestroyWindow (hwnd);
	}
}

_Ret_maybenull_
PITEM_LOG _app_notify_getobject (
	_In_ ULONG_PTR app_hash
)
{
	PITEM_APP ptr_app;
	PITEM_LOG ptr_log;

	ptr_app = _app_getappitem (app_hash);

	if (!ptr_app)
		return NULL;

	ptr_log = _r_obj_referencesafe (ptr_app->notification);

	_r_obj_dereference (ptr_app);

	return ptr_log;
}

_Ret_maybenull_
HICON _app_notify_getapp_icon (
	_In_ HWND hwnd
)
{
	PNOTIFY_CONTEXT context;

	context = _app_notify_getcontext (hwnd);

	if (!context)
		return NULL;

	return context->hicon;
}

ULONG_PTR _app_notify_getapp_id (
	_In_ HWND hwnd
)
{
	PNOTIFY_CONTEXT context;

	context = _app_notify_getcontext (hwnd);

	if (!context)
		return 0;

	return context->app_hash;
}

ULONG_PTR _app_notify_getnextapp_id (
	_In_ HWND hwnd
)
{
	PNOTIFY_CONTEXT context;
	PITEM_APP ptr_app = NULL;
	ULONG_PTR enum_key = 0;
	ULONG_PTR app_hash = 0;

	context = _app_notify_getcontext (hwnd);

	if (context)
		app_hash = context->app_hash;

	_r_queuedlock_acquireshared (&lock_apps);

	while (_r_obj_enumhashtablepointer (apps_table, &ptr_app, NULL, &enum_key))
	{
		if (!ptr_app->notification)
			continue;

		// exclude current app from enumeration
		if (ptr_app->app_hash == app_hash)
			continue;

		app_hash = ptr_app->app_hash;
		break;
	}

	_r_queuedlock_releaseshared (&lock_apps);

	if (context)
		context->app_hash = app_hash;

	return app_hash;
}

VOID _app_notify_setapp_icon (
	_In_ HWND hwnd,
	_In_opt_ HICON hicon
)
{
	PNOTIFY_CONTEXT context;
	HICON hicon_prev;

	context = _app_notify_getcontext (hwnd);

	if (!context)
		return;

	if (!hicon)
		hicon = _app_icons_getdefaultapp_hicon ();

	hicon_prev = context->hicon;
	context->hicon = hicon;

	RedrawWindow (hwnd, NULL, NULL, RDW_ALLCHILDREN | RDW_ERASE | RDW_INVALIDATE);

	if (hicon_prev)
		DestroyIcon (hicon_prev);
}

VOID _app_notify_setapp_id (
	_In_ HWND hwnd,
	_In_opt_ ULONG_PTR app_hash
)
{
	PNOTIFY_CONTEXT context;

	context = _app_notify_getcontext (hwnd);

	if (!context)
		return;

	context->app_hash = app_hash;
}

static VOID _nw_alert_layout (
	_In_ HWND hwnd
);

VOID _app_notify_show (
	_In_ HWND hwnd,
	_In_ PITEM_LOG ptr_log
)
{
	static R_STRINGREF loading_sr = PR_STRINGREF_INIT (SZ_LOADING);
	static R_STRINGREF empty_sr = PR_STRINGREF_INIT (SZ_EMPTY);

	WCHAR window_title[128];
	PITEM_APP ptr_app;
	PR_STRING localized_string = NULL;
	PR_STRING string = NULL;
	HDWP hdefer;
	BOOLEAN is_fullscreenmode;

	ptr_app = _app_getappitem (ptr_log->app_hash);

	if (!ptr_app)
	{
		DestroyWindow (hwnd);

		return;
	}

	// set notification information
	_app_notify_setapp_id (hwnd, ptr_log->app_hash);
	_app_notify_setapp_icon (hwnd, NULL);

	// set window title
	_r_str_printf (window_title, RTL_NUMBER_OF (window_title), L"%s - %s", _r_locale_getstring (IDS_NOTIFY_TITLE), _r_app_getname ());

	_r_ctrl_setstring (hwnd, 0, window_title);

	hdefer = BeginDeferWindowPos (2);

	// print name
	_r_obj_movereference (&localized_string, _r_obj_concatstrings (2, _r_locale_getstring (IDS_NAME), L":"));
	_r_obj_movereference (&string, _app_getappdisplayname (ptr_app, TRUE));

	_r_ctrl_settablestring (hwnd, &hdefer, IDC_FILE_ID, &localized_string->sr, IDC_FILE_TEXT, string ? &string->sr : &empty_sr);

	// print signature
	_r_obj_movereference (&localized_string, _r_obj_concatstrings (2, _r_locale_getstring (IDS_SIGNATURE), L":"));
	_r_ctrl_settablestring (hwnd, &hdefer, IDC_SIGNATURE_ID, &localized_string->sr, IDC_SIGNATURE_TEXT, &loading_sr);

	// print address
	_r_obj_movereference (&localized_string, _r_obj_concatstrings (2, _r_locale_getstring (IDS_ADDRESS), L":"));
	_r_ctrl_settablestring (hwnd, &hdefer, IDC_ADDRESS_ID, &localized_string->sr, IDC_ADDRESS_TEXT, &loading_sr);

	// print host
	_r_obj_movereference (&localized_string, _r_obj_concatstrings (2, _r_locale_getstring (IDS_HOST), L":"));
	_r_ctrl_settablestring (hwnd, &hdefer, IDC_HOST_ID, &localized_string->sr, IDC_HOST_TEXT, &loading_sr);

	// print port
	_r_obj_movereference (&localized_string, _r_obj_concatstrings (2, _r_locale_getstring (IDS_PORT), L":"));
	_r_obj_movereference (&string, _app_formatport (ptr_log->remote_port, ptr_log->protocol));

	_r_ctrl_settablestring (hwnd, &hdefer, IDC_PORT_ID, &localized_string->sr, IDC_PORT_TEXT, string ? &string->sr : &empty_sr);

	// print direction
	_r_obj_movereference (&localized_string, _r_obj_concatstrings (2, _r_locale_getstring (IDS_DIRECTION), L":"));
	_r_obj_movereference (&string, _app_db_getdirectionname (ptr_log->direction, ptr_log->is_loopback, TRUE));

	_r_ctrl_settablestring (hwnd, &hdefer, IDC_DIRECTION_ID, &localized_string->sr, IDC_DIRECTION_TEXT, string ? &string->sr : &empty_sr);

	// print filter name
	_r_obj_movereference (&localized_string, _r_obj_concatstrings (2, _r_locale_getstring (IDS_FILTER), L":"));
	_r_ctrl_settablestring (hwnd, &hdefer, IDC_FILTER_ID, &localized_string->sr, IDC_FILTER_TEXT, ptr_log->filter_name ? &ptr_log->filter_name->sr : &empty_sr);

	// print date
	_r_obj_movereference (&localized_string, _r_obj_concatstrings (2, _r_locale_getstring (IDS_DATE), L":"));
	_r_obj_movereference (&string, _r_format_unixtime (ptr_log->timestamp, FDTF_SHORTDATE | FDTF_LONGTIME));

	_r_ctrl_settablestring (hwnd, &hdefer, IDC_DATE_ID, &localized_string->sr, IDC_DATE_TEXT, string ? &string->sr : &empty_sr);

	if (hdefer)
		EndDeferWindowPos (hdefer);

	//_r_ctrl_setstring (hwnd, IDC_RULES_BTN, _r_locale_getstring (IDS_TRAY_RULES));
	_r_ctrl_setstring (hwnd, IDC_ALLOW_BTN, _r_locale_getstring (IDS_ACTION_ALLOW));
	_r_ctrl_setstring (hwnd, IDC_BLOCK_BTN, _r_locale_getstring (IDS_ACTION_BLOCK));

	// prevent fullscreen apps lose focus
	is_fullscreenmode = _r_wnd_isfullscreenmode ();

	if (!is_fullscreenmode)
		_r_wnd_top (hwnd, TRUE);

	// set safety timeout
	_app_notify_settimeout (hwnd);

	// NapWall: fixed size custom-painted alert, before positioning
	_nw_alert_layout (hwnd);

	// set correct position
	_app_notify_setposition (hwnd, FALSE);

	ShowWindow (hwnd, SW_SHOWNOACTIVATE);

	InvalidateRect (hwnd, NULL, TRUE);

	// query busy information
	_app_notify_queueinfo (hwnd, ptr_log);

	if (string)
		_r_obj_dereference (string);

	if (localized_string)
		_r_obj_dereference (localized_string);

	_r_obj_dereference (ptr_app);
}

// Play notification sound even if system have "nosound" mode
VOID _app_notify_playsound ()
{
	static volatile PR_STRING cached_path = NULL;

	PR_STRING current_path;
	PR_STRING path;
	HANDLE hkey;
	ULONG flags = SND_ASYNC | SND_NODEFAULT | SND_NOWAIT | SND_SENTRY;
	NTSTATUS status;

	current_path = _InterlockedCompareExchangePointer (&cached_path, NULL, NULL);

	if (_r_obj_isstringempty (current_path) || !_r_fs_exists (&current_path->sr))
	{
		status = _r_reg_openkey (HKEY_CURRENT_USER, L"AppEvents\\Schemes\\Apps\\.Default\\" NOTIFY_SOUND_NAME L"\\.Default", 0, KEY_READ, &hkey);

		if (NT_SUCCESS (status))
		{
			status = _r_reg_querystring (hkey, NULL, TRUE, &path);

			if (NT_SUCCESS (status))
			{
				current_path = _InterlockedCompareExchangePointer (&cached_path, path, current_path);

				if (current_path)
					_r_obj_dereference (path);
			}

			NtClose (hkey);
		}
	}

	if (_r_obj_isstringempty (current_path) || !_r_fs_exists (&current_path->sr) || !PlaySoundW (current_path->buffer, NULL, flags | SND_FILENAME))
		PlaySoundW (NOTIFY_SOUND_NAME, NULL, flags);
}

VOID _app_notify_queueinfo (
	_In_ HWND hwnd,
	_In_ PITEM_LOG ptr_log
)
{
	PITEM_CONTEXT context;

	context = _r_freelist_allocateitem (&context_free_list);

	context->hwnd = hwnd;
	context->base_address = _r_obj_reference (ptr_log);

	_r_workqueue_queueitem (&resolve_notify_queue, &_app_queue_notifyinformation, context);
}

VOID _app_notify_killprocess (
	_In_ HWND hwnd
)
{
	PSYSTEM_PROCESS_INFORMATION spi;
	PSYSTEM_PROCESS_INFORMATION process;
	PNOTIFY_CONTEXT context;
	HANDLE process_handle;
	PITEM_APP ptr_app;
	PR_STRING path;
	PR_STRING file_name;
	NTSTATUS status;

	context = _app_notify_getcontext (hwnd);

	if (!context)
		return;

	ptr_app = _app_getappitem (context->app_hash);

	if (!ptr_app)
		return;

	status = _r_sys_enumprocesses (&spi);

	if (!NT_SUCCESS (status))
	{
		_r_show_errormessage (hwnd, L"Cannot enumerate processes!", status, NULL, ET_NATIVE);

		_r_log (LOG_LEVEL_ERROR, NULL, L"_r_sys_enumprocesses", status, NULL);

		return;
	}

	file_name = _r_path_getbasenamestring (&ptr_app->real_path->sr);

	process = PR_FIRST_PROCESS (spi);

	do
	{
		if (!process->ImageName.Buffer)
			continue;

		if (_r_str_compare (process->ImageName.Buffer, file_name->buffer, TRUE) == 0)
		{
			status = _r_sys_getprocessimagepathbyid (process->UniqueProcessId, TRUE, &path);

			if (NT_SUCCESS (status))
			{
				if (_r_str_isequal (&path->sr, &ptr_app->real_path->sr, TRUE))
				{
					status = _r_sys_openprocess (process->UniqueProcessId, PROCESS_TERMINATE, &process_handle);

					if (NT_SUCCESS (status))
					{
						status = NtTerminateProcess (process_handle, STATUS_SUCCESS);

						if (!NT_SUCCESS (status))
							_r_show_errormessage (hwnd, L"Cannot terminate process!", status, process->ImageName.Buffer, ET_NATIVE);

						NtClose (process_handle);
					}
					else
					{
						_r_show_errormessage (hwnd, L"Cannot open process!", status, process->ImageName.Buffer, ET_NATIVE);
					}
				}

				_r_obj_dereference (path);
			}
			else
			{
				_r_show_errormessage (hwnd, L"Cannot get process path!", status, process->ImageName.Buffer, ET_NATIVE);
			}
		}
	}
	while (process = PR_NEXT_PROCESS (process));

	_r_obj_dereference (file_name);

	_r_mem_free (spi);
}

VOID _app_notify_refresh (
	_In_ HWND hwnd
)
{
	PITEM_LOG ptr_log;
	ULONG_PTR app_hash;

	if (!_r_wnd_isvisible (hwnd, TRUE))
	{
		DestroyWindow (hwnd);

		return;
	}

	if (!_r_config_getboolean (L"IsNotificationsEnabled", TRUE))
	{
		DestroyWindow (hwnd);

		return;
	}

	app_hash = _app_notify_getapp_id (hwnd);
	ptr_log = _app_notify_getobject (app_hash);

	if (!ptr_log)
	{
		DestroyWindow (hwnd);

		return;
	}

	_app_notify_show (hwnd, ptr_log);

	_r_obj_dereference (ptr_log);
}

VOID _app_notify_setposition (
	_In_ HWND hwnd,
	_In_ BOOLEAN is_forced
)
{
	MONITORINFO monitor_info = {0};
	APPBARDATA taskbar_rect = {0};
	R_RECTANGLE window_rect;
	HMONITOR hmonitor;
	PRECT rect;
	LONG dpi_value;
	LONG border_x;
	BOOLEAN is_intray;

	_r_wnd_getposition (hwnd, &window_rect);

	if (!is_forced && _r_wnd_isvisible (hwnd, FALSE))
	{
		_r_wnd_adjustrectangletoworkingarea (&window_rect, hwnd);
		_r_wnd_setposition (hwnd, &window_rect.position, NULL);

		return;
	}

	is_intray = _r_config_getboolean (L"IsNotificationsOnTray", FALSE);

	if (is_intray)
	{
		monitor_info.cbSize = sizeof (monitor_info);

		hmonitor = MonitorFromWindow (hwnd, MONITOR_DEFAULTTONEAREST);

		if (GetMonitorInfoW (hmonitor, &monitor_info))
		{
			taskbar_rect.cbSize = sizeof (taskbar_rect);

			if (SHAppBarMessage (ABM_GETTASKBARPOS, &taskbar_rect))
			{
				dpi_value = _r_dc_getwindowdpi (hwnd);

				border_x = _r_dc_getsystemmetrics (SM_CXBORDER, dpi_value);
				rect = &monitor_info.rcWork;

				if (taskbar_rect.uEdge == ABE_LEFT)
				{
					window_rect.left = taskbar_rect.rc.right + border_x;
					window_rect.top = (rect->bottom - window_rect.height) - border_x;
				}
				else if (taskbar_rect.uEdge == ABE_TOP)
				{
					window_rect.left = (rect->right - window_rect.width) - border_x;
					window_rect.top = taskbar_rect.rc.bottom + border_x;
				}
				else if (taskbar_rect.uEdge == ABE_RIGHT)
				{
					window_rect.left = (rect->right - window_rect.width) - border_x;
					window_rect.top = (rect->bottom - window_rect.height) - border_x;
				}
				else //if (taskbar_rect.uEdge == ABE_BOTTOM)
				{
					window_rect.left = (rect->right - window_rect.width) - border_x;
					window_rect.top = (rect->bottom - window_rect.height) - border_x;
				}

				_r_wnd_adjustrectangletoworkingarea (&window_rect, NULL);
				_r_wnd_setposition (hwnd, &window_rect.position, NULL);

				return;
			}
		}
	}

	// display window on center (depends on error, config etc...)
	_r_wnd_center (hwnd, NULL);

	_r_window_restoreposition (hwnd, L"notification");
}

VOID _app_notify_settimeout (
	_In_ HWND hwnd
)
{
	_r_ctrl_enable (hwnd, IDC_RULES_BTN, FALSE);
	_r_ctrl_enable (hwnd, IDC_KILLPROCESS_BTN, FALSE);
	_r_ctrl_enable (hwnd, IDC_ALLOW_BTN, FALSE);
	_r_ctrl_enable (hwnd, IDC_BLOCK_BTN, FALSE);
	_r_ctrl_enable (hwnd, IDC_NEXT_BTN, FALSE);

	SetTimer (hwnd, NOTIFY_TIMER_SAFETY_ID, NOTIFY_TIMER_SAFETY_TIMEOUT, NULL);
}

VOID _app_notify_initialize (
	_Inout_ PNOTIFY_CONTEXT context,
	_In_ LONG dpi_value
)
{
	NONCLIENTMETRICS ncm = {0};
	HBITMAP hbmp_allow;
	HBITMAP hbmp_block;
	HBITMAP hbmp_cross;
	HBITMAP hbmp_next;
	HBITMAP hbmp_rules;
	LONG icon_small;
	LONG icon_large;

	// destroy previous resources
	SAFE_DELETE_OBJECT (context->hfont_title);
	SAFE_DELETE_OBJECT (context->hfont_link);
	SAFE_DELETE_OBJECT (context->hfont_text);

	SAFE_DELETE_ICON (context->hico_allow);
	SAFE_DELETE_ICON (context->hico_block);
	SAFE_DELETE_ICON (context->hico_cross);
	SAFE_DELETE_ICON (context->hico_next);
	SAFE_DELETE_ICON (context->hico_rules);

	icon_small = _r_dc_getsystemmetrics (SM_CXSMICON, dpi_value);
	icon_large = _r_dc_getsystemmetrics (SM_CXICON, dpi_value);

	// set window icon
	_r_wnd_seticon (
		context->hwnd,
		_r_sys_loadsharedicon (NULL, MAKEINTRESOURCE (SIH_EXCLAMATION), icon_small),
		_r_sys_loadsharedicon (NULL, MAKEINTRESOURCE (SIH_EXCLAMATION), icon_large)
	);

	// set window font
	ncm.cbSize = sizeof (ncm);

	if (_r_dc_getsystemparametersinfo (SPI_GETNONCLIENTMETRICS, ncm.cbSize, &ncm, dpi_value))
	{
		context->hfont_title = _app_createfont (&ncm.lfCaptionFont, 12, FALSE, dpi_value);
		context->hfont_link = _app_createfont (&ncm.lfMessageFont, 9, TRUE, dpi_value);
		context->hfont_text = _app_createfont (&ncm.lfMessageFont, 9, FALSE, dpi_value);

		_r_ctrl_setfont (context->hwnd, 0, context->hfont_text);

		_r_ctrl_setfont (context->hwnd, IDC_HEADER_ID, context->hfont_title);
		_r_ctrl_setfont (context->hwnd, IDC_FILE_TEXT, context->hfont_link);

		for (INT i = IDC_SIGNATURE_TEXT; i <= IDC_DATE_TEXT; i++)
			_r_ctrl_settextmargin (context->hwnd, i, 0, 0);

		for (INT i = IDC_SIGNATURE_TEXT; i <= IDC_NEXT_BTN; i++)
			_r_ctrl_setfont (context->hwnd, i, context->hfont_text);
	}

	// load images
	_r_res_loadimage (_r_sys_getimagebase (), L"PNG", MAKEINTRESOURCE (IDP_SETTINGS), &GUID_ContainerFormatPng, icon_small, icon_small, &hbmp_rules);
	_r_res_loadimage (_r_sys_getimagebase (), L"PNG", MAKEINTRESOURCE (IDP_ALLOW), &GUID_ContainerFormatPng, icon_small, icon_small, &hbmp_allow);
	_r_res_loadimage (_r_sys_getimagebase (), L"PNG", MAKEINTRESOURCE (IDP_BLOCK), &GUID_ContainerFormatPng, icon_small, icon_small, &hbmp_block);
	_r_res_loadimage (_r_sys_getimagebase (), L"PNG", MAKEINTRESOURCE (IDP_CROSS), &GUID_ContainerFormatPng, icon_small, icon_small, &hbmp_cross);
	_r_res_loadimage (_r_sys_getimagebase (), L"PNG", MAKEINTRESOURCE (IDP_NEXT), &GUID_ContainerFormatPng, icon_small, icon_small, &hbmp_next);

	// set button configuration
	if (hbmp_rules)
	{
		context->hico_rules = _r_dc_bitmaptoicon (hbmp_rules, icon_small, icon_small);

		DeleteObject (hbmp_rules);
	}

	if (hbmp_cross)
	{
		context->hico_cross = _r_dc_bitmaptoicon (hbmp_cross, icon_small, icon_small);

		DeleteObject (hbmp_cross);
	}

	if (hbmp_allow)
	{
		context->hico_allow = _r_dc_bitmaptoicon (hbmp_allow, icon_small, icon_small);

		DeleteObject (hbmp_allow);
	}

	if (hbmp_block)
	{
		context->hico_block = _r_dc_bitmaptoicon (hbmp_block, icon_small, icon_small);

		DeleteObject (hbmp_block);
	}

	if (hbmp_next)
	{
		context->hico_next = _r_dc_bitmaptoicon (hbmp_next, icon_small, icon_small);

		DeleteObject (hbmp_next);
	}

	_r_ctrl_seticon (context->hwnd, IDC_RULES_BTN, context->hico_rules);
	_r_ctrl_seticon (context->hwnd, IDC_KILLPROCESS_BTN, context->hico_cross);
	_r_ctrl_seticon (context->hwnd, IDC_ALLOW_BTN, context->hico_allow);
	_r_ctrl_seticon (context->hwnd, IDC_BLOCK_BTN, context->hico_block);
	_r_ctrl_seticon (context->hwnd, IDC_NEXT_BTN, context->hico_next);

	_r_ctrl_setbuttonmargins (context->hwnd, IDC_RULES_BTN, dpi_value);
	_r_ctrl_setbuttonmargins (context->hwnd, IDC_KILLPROCESS_BTN, dpi_value);
	_r_ctrl_setbuttonmargins (context->hwnd, IDC_ALLOW_BTN, dpi_value);
	_r_ctrl_setbuttonmargins (context->hwnd, IDC_BLOCK_BTN, dpi_value);
	_r_ctrl_setbuttonmargins (context->hwnd, IDC_NEXT_BTN, dpi_value);
}

VOID _app_notify_destroy (
	_In_ HWND hwnd
)
{
	PNOTIFY_CONTEXT context;

	context = _app_notify_getcontext (hwnd);

	if (!context)
		return;

	_app_notify_setcontext (hwnd, NULL);

	SAFE_DELETE_ICON (context->hicon);

	SAFE_DELETE_OBJECT (context->hfont_title);
	SAFE_DELETE_OBJECT (context->hfont_link);
	SAFE_DELETE_OBJECT (context->hfont_text);

	SAFE_DELETE_ICON (context->hico_allow);
	SAFE_DELETE_ICON (context->hico_block);
	SAFE_DELETE_ICON (context->hico_cross);
	SAFE_DELETE_ICON (context->hico_rules);

	_r_mem_free (context);
}

VOID _app_notify_drawgradient (
	_In_ HDC hdc,
	_In_ LPCRECT rect
)
{
	// Crimson Noir 2: flat raised header, crimson accent bar on the left, hairline below
	RECT part;
	LONG bar_width = max (_r_calc_rectheight (rect) / 14, 3);

	SetDCBrushColor (hdc, RGB (0x1C, 0x18, 0x1C));
	FillRect (hdc, rect, GetStockObject (DC_BRUSH));

	SetRect (&part, rect->left, rect->top, rect->left + bar_width, rect->bottom);
	SetDCBrushColor (hdc, RGB (0xE5, 0x29, 0x3B));
	FillRect (hdc, &part, GetStockObject (DC_BRUSH));

	SetRect (&part, rect->left, rect->bottom - 1, rect->right, rect->bottom);
	SetDCBrushColor (hdc, RGB (0x23, 0x20, 0x26));
	FillRect (hdc, &part, GetStockObject (DC_BRUSH));
}

//
// NapWall: the new-program alert is painted in one piece by NwAlert_Render
// (dashboard_render.cpp). The dialog controls stay as hidden data holders, so the
// original logic (async signature/host lookup, safety timeout, commands) keeps working.
//

#define NW_ALERT_TIMER_ID 4242
#define NW_ALERT_TIMER_MS 200

static NW_ALERT_VIEW nw_alert_last = {0};
static INT nw_alert_hover = NW_AHIT_NONE;
static INT nw_alert_press = NW_AHIT_NONE;
static BOOLEAN nw_alert_tracking = FALSE;

static BOOL CALLBACK _nw_alert_hidechild (
	_In_ HWND hchild,
	_In_ LPARAM lparam
)
{
	UNREFERENCED_PARAMETER (lparam);

	if (IsWindowVisible (hchild))
		ShowWindow (hchild, SW_HIDE);

	return TRUE;
}

static VOID _nw_alert_layout (
	_In_ HWND hwnd
)
{
	RECT client;
	RECT frame;
	LONG dpi_value;
	LONG width;
	LONG height;

	dpi_value = _r_dc_getwindowdpi (hwnd);

	width = _r_dc_getdpi (NW_ALERT_W, dpi_value);
	height = _r_dc_getdpi (NW_ALERT_H, dpi_value);

	EnumChildWindows (hwnd, &_nw_alert_hidechild, 0);

	if (!GetClientRect (hwnd, &client))
		return;

	if (client.right == width && client.bottom == height)
		return;

	SetRect (&frame, 0, 0, width, height);
	AdjustWindowRectEx (&frame, (DWORD)GetWindowLongPtrW (hwnd, GWL_STYLE), FALSE, (DWORD)GetWindowLongPtrW (hwnd, GWL_EXSTYLE));

	SetWindowPos (hwnd, NULL, 0, 0, _r_calc_rectwidth (&frame), _r_calc_rectheight (&frame), SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
}

static VOID _nw_alert_initskin (
	_In_ HWND hwnd
)
{
	// dark frame
	DwmSetWindowAttribute (hwnd, 20, &(BOOL){TRUE}, sizeof (BOOL));

	_nw_alert_layout (hwnd);
}

static VOID _nw_alert_gettext (
	_In_ HWND hwnd,
	_In_ INT ctrl_id,
	_Out_writes_ (length) LPWSTR buffer,
	_In_ INT length
)
{
	buffer[0] = UNICODE_NULL;

	GetDlgItemTextW (hwnd, ctrl_id, buffer, length);

	if (_r_str_compare (buffer, SZ_EMPTY, TRUE) == 0)
		buffer[0] = UNICODE_NULL;
}

static BOOLEAN _nw_alert_hasnext (
	_In_ HWND hwnd
)
{
	PITEM_APP ptr_app = NULL;
	ULONG_PTR current;
	ULONG_PTR enum_key = 0;
	BOOLEAN is_found = FALSE;

	current = _app_notify_getapp_id (hwnd);

	_r_queuedlock_acquireshared (&lock_apps);

	while (_r_obj_enumhashtablepointer (apps_table, &ptr_app, NULL, &enum_key))
	{
		if (ptr_app->notification && ptr_app->app_hash != current)
		{
			is_found = TRUE;
			break;
		}
	}

	_r_queuedlock_releaseshared (&lock_apps);

	return is_found;
}

static VOID _nw_alert_getview (
	_In_ HWND hwnd,
	_Out_ PNW_ALERT_VIEW view
)
{
	WCHAR address[128];
	WCHAR host[128];
	WCHAR filter[128];
	LPCWSTR unsigned_text;

	RtlZeroMemory (view, sizeof (NW_ALERT_VIEW));

	_nw_alert_gettext (hwnd, IDC_FILE_TEXT, view->app, RTL_NUMBER_OF (view->app));
	_nw_alert_gettext (hwnd, IDC_SIGNATURE_TEXT, view->signer, RTL_NUMBER_OF (view->signer));
	_nw_alert_gettext (hwnd, IDC_PORT_TEXT, view->port, RTL_NUMBER_OF (view->port));
	_nw_alert_gettext (hwnd, IDC_DIRECTION_TEXT, view->direction, RTL_NUMBER_OF (view->direction));
	_nw_alert_gettext (hwnd, IDC_DATE_TEXT, view->time, RTL_NUMBER_OF (view->time));
	_nw_alert_gettext (hwnd, IDC_ADDRESS_TEXT, address, RTL_NUMBER_OF (address));
	_nw_alert_gettext (hwnd, IDC_HOST_TEXT, host, RTL_NUMBER_OF (host));
	_nw_alert_gettext (hwnd, IDC_FILTER_TEXT, filter, RTL_NUMBER_OF (filter));

	if (_r_str_compare (view->signer, SZ_LOADING, TRUE) == 0)
	{
		view->is_signloading = TRUE;
		view->signer[0] = UNICODE_NULL;
	}
	else
	{
		unsigned_text = _r_locale_getstring (IDS_SIGN_UNSIGNED);

		if (unsigned_text && _r_str_compare (view->signer, unsigned_text, TRUE) == 0)
			view->signer[0] = UNICODE_NULL;
	}

	// host name when known, otherwise the bare address
	if (host[0] && _r_str_compare (host, SZ_LOADING, TRUE) != 0)
	{
		if (address[0] && _r_str_compare (address, SZ_LOADING, TRUE) != 0 && _r_str_compare (address, host, TRUE) != 0)
			_r_str_printf (view->target, RTL_NUMBER_OF (view->target), L"%s (%s)", host, address);
		else
			_r_str_copy (view->target, RTL_NUMBER_OF (view->target), host);
	}
	else if (address[0] && _r_str_compare (address, SZ_LOADING, TRUE) != 0)
	{
		_r_str_copy (view->target, RTL_NUMBER_OF (view->target), address);
	}
	else
	{
		_r_str_copy (view->target, RTL_NUMBER_OF (view->target), L"Looking up address\x2026");
	}

	view->is_ready = _r_ctrl_isenabled (hwnd, IDC_ALLOW_BTN);
	view->is_killed = view->is_ready && !_r_ctrl_isenabled (hwnd, IDC_KILLPROCESS_BTN);
	view->is_panic = (wcsstr (filter, L"PanicLockdown") != NULL);
	view->has_next = _nw_alert_hasnext (hwnd);
	view->hover = nw_alert_hover;
	view->press = nw_alert_press;
}

static VOID _nw_alert_paint (
	_In_ HWND hwnd,
	_In_ HDC hdc
)
{
	NW_ALERT_VIEW view;
	RECT client;
	RECT tile;
	HBITMAP hbitmap;
	HGDIOBJ old_bitmap;
	HICON hicon;
	HDC hmem;
	LONG dpi_value;
	LONG size;

	if (!GetClientRect (hwnd, &client) || client.right <= 0 || client.bottom <= 0)
		return;

	dpi_value = _r_dc_getwindowdpi (hwnd);

	_nw_alert_getview (hwnd, &view);

	nw_alert_last = view;

	hmem = CreateCompatibleDC (hdc);

	if (!hmem)
		return;

	hbitmap = CreateCompatibleBitmap (hdc, client.right, client.bottom);

	if (!hbitmap)
	{
		DeleteDC (hmem);
		return;
	}

	old_bitmap = SelectObject (hmem, hbitmap);

	NwAlert_Render (hmem, client.right, client.bottom, (UINT)dpi_value, &view);

	// real program icon inside the tile
	hicon = _app_notify_getapp_icon (hwnd);

	if (hicon && NwAlert_GetRect (-1, &tile))
	{
		size = _r_dc_getdpi (32, dpi_value);

		DrawIconEx (hmem, tile.left + (_r_calc_rectwidth (&tile) - size) / 2, tile.top + (_r_calc_rectheight (&tile) - size) / 2, hicon, size, size, 0, NULL, DI_NORMAL);
	}

	BitBlt (hdc, 0, 0, client.right, client.bottom, hmem, 0, 0, SRCCOPY);

	SelectObject (hmem, old_bitmap);
	DeleteObject (hbitmap);
	DeleteDC (hmem);
}

// repaint only when something the user can see has changed
static VOID _nw_alert_poll (
	_In_ HWND hwnd
)
{
	NW_ALERT_VIEW view;

	_nw_alert_layout (hwnd);
	_nw_alert_getview (hwnd, &view);

	if (memcmp (&view, &nw_alert_last, sizeof (NW_ALERT_VIEW)) != 0)
		InvalidateRect (hwnd, NULL, FALSE);
}

static VOID _nw_alert_popup (
	_In_ HWND hwnd,
	_In_ INT part
)
{
	PITEM_LOG ptr_log;
	HMENU hsubmenu;
	ULONG_PTR app_hash;
	RECT rect;
	POINT pt;

	if (!_r_ctrl_isenabled (hwnd, IDC_ALLOW_BTN))
		return;

	app_hash = _app_notify_getapp_id (hwnd);

	if (!app_hash)
		return;

	hsubmenu = CreatePopupMenu ();

	if (!hsubmenu)
		return;

	if (part == NW_AHIT_RULES)
	{
		ptr_log = _app_notify_getobject (app_hash);

		_app_generate_rulescontrol (hsubmenu, app_hash, ptr_log);

		if (ptr_log)
			_r_obj_dereference (ptr_log);
	}
	else
	{
		_app_generate_timerscontrol (hsubmenu, app_hash);
	}

	if (NwAlert_GetRect (part, &rect))
	{
		pt.x = rect.left;
		pt.y = rect.bottom + _r_dc_getdpi (4, _r_dc_getwindowdpi (hwnd));

		ClientToScreen (hwnd, &pt);

		_r_menu_popup (hsubmenu, hwnd, &pt, TRUE);
	}

	DestroyMenu (hsubmenu);
}

static VOID _nw_alert_click (
	_In_ HWND hwnd,
	_In_ INT part
)
{
	switch (part)
	{
		case NW_AHIT_CLOSE:
		{
			DestroyWindow (hwnd);
			break;
		}

		case NW_AHIT_ALLOW:
		{
			_r_ctrl_sendcommand (hwnd, IDC_ALLOW_BTN, 0);
			break;
		}

		case NW_AHIT_BLOCK:
		{
			_r_ctrl_sendcommand (hwnd, IDC_BLOCK_BTN, 0);
			break;
		}

		case NW_AHIT_NEXT:
		{
			_r_ctrl_sendcommand (hwnd, IDC_NEXT_BTN, 0);
			break;
		}

		case NW_AHIT_KILL:
		{
			if (_r_ctrl_isenabled (hwnd, IDC_KILLPROCESS_BTN))
				_r_ctrl_sendcommand (hwnd, IDC_KILLPROCESS_BTN, 0);

			break;
		}

		case NW_AHIT_ALLOW_FOR:
		case NW_AHIT_RULES:
		{
			_nw_alert_popup (hwnd, part);
			break;
		}

		case NW_AHIT_APP:
		{
			_r_ctrl_sendcommand (hwnd, IDC_FILE_TEXT, 0);
			break;
		}
	}
}

INT_PTR CALLBACK NotificationProc (
	_In_ HWND hwnd,
	_In_ UINT msg,
	_In_ WPARAM wparam,
	_In_ LPARAM lparam
)
{
	switch (msg)
	{
		case WM_INITDIALOG:
		{
			PNOTIFY_CONTEXT context;
			PITEM_LOG ptr_log;
			HWND current_hwnd;
			HWND htip;
			LONG dpi_value;

			current_hwnd = _InterlockedCompareExchangePointer (&config.hnotification, hwnd, config.hnotification);

			if (current_hwnd)
				DestroyWindow (current_hwnd);

			// initialize window context
			context = _r_mem_allocate (sizeof (NOTIFY_CONTEXT));

			_app_notify_setcontext (hwnd, context);

			// set correct position
			_app_notify_setposition (hwnd, FALSE);

			dpi_value = _r_dc_getwindowdpi (hwnd);

			_app_notify_initialize (context, dpi_value);

			// initialize tips
			htip = _r_ctrl_createtip (hwnd);

			if (htip)
			{
				_r_ctrl_settiptext (htip, hwnd, IDC_FILE_TEXT, LPSTR_TEXTCALLBACK);
				_r_ctrl_settiptext (htip, hwnd, IDC_RULES_BTN, LPSTR_TEXTCALLBACK);
				_r_ctrl_settiptext (htip, hwnd, IDC_KILLPROCESS_BTN, LPSTR_TEXTCALLBACK);
				_r_ctrl_settiptext (htip, hwnd, IDC_ALLOW_BTN, LPSTR_TEXTCALLBACK);
				_r_ctrl_settiptext (htip, hwnd, IDC_BLOCK_BTN, LPSTR_TEXTCALLBACK);
				_r_ctrl_settiptext (htip, hwnd, IDC_NEXT_BTN, L"NEXT!");
			}

			// display log information
			ptr_log = (PITEM_LOG)lparam;

			_app_notify_show (hwnd, ptr_log);

			NtSetEvent (config.hnotify_evt, NULL);

			_r_obj_dereference (ptr_log);

			_nw_alert_initskin (hwnd);

			nw_alert_hover = NW_AHIT_NONE;
			nw_alert_press = NW_AHIT_NONE;
			nw_alert_tracking = FALSE;

			SetTimer (hwnd, NW_ALERT_TIMER_ID, NW_ALERT_TIMER_MS, NULL);

			break;
		}

		case WM_CLOSE:
		{
			DestroyWindow (hwnd);
			break;
		}

		case WM_DESTROY:
		{
			_r_window_saveposition (hwnd, L"notification");
			break;
		}

		case WM_NCDESTROY:
		{
			_InterlockedCompareExchangePointer (&config.hnotification, NULL, config.hnotification);

			_app_notify_destroy (hwnd);

			break;
		}

		case WM_TIMER:
		{
			if (wparam == NW_ALERT_TIMER_ID)
			{
				_nw_alert_poll (hwnd);
				break;
			}

			KillTimer (hwnd, wparam);

			if (wparam != NOTIFY_TIMER_SAFETY_ID)
				break;

			_r_ctrl_enable (hwnd, IDC_RULES_BTN, TRUE);
			_r_ctrl_enable (hwnd, IDC_KILLPROCESS_BTN, TRUE);
			_r_ctrl_enable (hwnd, IDC_ALLOW_BTN, TRUE);
			_r_ctrl_enable (hwnd, IDC_BLOCK_BTN, TRUE);
			_r_ctrl_enable (hwnd, IDC_NEXT_BTN, TRUE);

			break;
		}

		case WM_DPICHANGED:
		{
			PNOTIFY_CONTEXT context;

			context = _app_notify_getcontext (hwnd);

			_r_wnd_message_dpichanged (hwnd, wparam, lparam);

			if (context)
				_app_notify_initialize (context, LOWORD (wparam));

			_app_notify_refresh (hwnd);

			_nw_alert_layout (hwnd);

			InvalidateRect (hwnd, NULL, FALSE);

			break;
		}

		case WM_SETTINGCHANGE:
		{
			_r_wnd_message_settingchange (hwnd, wparam, lparam);
			break;
		}

		case WM_PAINT:
		{
			PAINTSTRUCT ps;
			HDC hdc;

			hdc = BeginPaint (hwnd, &ps);

			if (!hdc)
				break;

			_nw_alert_paint (hwnd, hdc);

			EndPaint (hwnd, &ps);

			break;
		}

		case WM_ERASEBKGND:
		{
			SetWindowLongPtrW (hwnd, DWLP_MSGRESULT, TRUE);
			return TRUE;
		}

		case WM_SETCURSOR:
		{
			POINT pt;

			if ((HWND)wparam != hwnd || LOWORD (lparam) != HTCLIENT)
				break;

			GetCursorPos (&pt);
			ScreenToClient (hwnd, &pt);

			if (NwAlert_HitTest (pt.x, pt.y) != NW_AHIT_NONE)
			{
				SetCursor (LoadCursorW (NULL, IDC_HAND));

				SetWindowLongPtrW (hwnd, DWLP_MSGRESULT, TRUE);

				return TRUE;
			}

			break;
		}

		case WM_MOUSEMOVE:
		{
			INT part = NwAlert_HitTest (GET_X_LPARAM (lparam), GET_Y_LPARAM (lparam));

			if (!nw_alert_tracking)
			{
				TRACKMOUSEEVENT tme = {0};

				tme.cbSize = sizeof (tme);
				tme.dwFlags = TME_LEAVE;
				tme.hwndTrack = hwnd;

				nw_alert_tracking = !!TrackMouseEvent (&tme);
			}

			if (part != nw_alert_hover)
			{
				nw_alert_hover = part;
				InvalidateRect (hwnd, NULL, FALSE);
			}

			break;
		}

		case WM_MOUSELEAVE:
		{
			nw_alert_tracking = FALSE;

			if (nw_alert_hover != NW_AHIT_NONE || nw_alert_press != NW_AHIT_NONE)
			{
				nw_alert_hover = NW_AHIT_NONE;
				nw_alert_press = NW_AHIT_NONE;

				InvalidateRect (hwnd, NULL, FALSE);
			}

			break;
		}

		case WM_LBUTTONDOWN:
		{
			INT part = NwAlert_HitTest (GET_X_LPARAM (lparam), GET_Y_LPARAM (lparam));

			if (part == NW_AHIT_NONE)
			{
				// empty space drags the alert
				_r_wnd_sendmessage (hwnd, 0, WM_SYSCOMMAND, SC_MOVE | HTCAPTION, 0);
				break;
			}

			nw_alert_press = part;

			SetCapture (hwnd);
			InvalidateRect (hwnd, NULL, FALSE);

			break;
		}

		case WM_LBUTTONUP:
		{
			INT part = NwAlert_HitTest (GET_X_LPARAM (lparam), GET_Y_LPARAM (lparam));
			INT pressed = nw_alert_press;

			nw_alert_press = NW_AHIT_NONE;

			if (GetCapture () == hwnd)
				ReleaseCapture ();

			InvalidateRect (hwnd, NULL, FALSE);

			if (pressed != NW_AHIT_NONE && part == pressed)
				_nw_alert_click (hwnd, part);

			break;
		}

		case WM_ENTERSIZEMOVE:
		case WM_EXITSIZEMOVE:
		case WM_CAPTURECHANGED:
		{
			HCURSOR hcursor;
			LONG_PTR ex_style;

			ex_style = _r_wnd_getstyle (hwnd, GWL_EXSTYLE);

			if (!(ex_style & WS_EX_LAYERED))
				_r_wnd_setstyle (hwnd, WS_EX_LAYERED, WS_EX_LAYERED, GWL_EXSTYLE);

			hcursor = LoadCursorW (NULL, (msg == WM_ENTERSIZEMOVE) ? IDC_SIZEALL : IDC_ARROW);

			SetLayeredWindowAttributes (hwnd, 0, (msg == WM_ENTERSIZEMOVE) ? 150 : 255, LWA_ALPHA);
			SetCursor (hcursor);

			break;
		}

		case WM_NOTIFY:
		{
			LPNMHDR nmlp;

			nmlp = (LPNMHDR)lparam;

			switch (nmlp->code)
			{
				case BCN_DROPDOWN:
				{
					PNOTIFY_CONTEXT context;
					PITEM_LOG ptr_log;
					R_RECTANGLE rectangle;
					RECT rect;
					HMENU hsubmenu;
					INT ctrl_id;

					ctrl_id = (INT)(INT_PTR)nmlp->idFrom;

					if (!_r_ctrl_isenabled (hwnd, ctrl_id))
						break;

					if (ctrl_id != IDC_ALLOW_BTN && ctrl_id != IDC_RULES_BTN)
						break;

					context = _app_notify_getcontext (hwnd);

					if (!context)
						break;

					ptr_log = _app_notify_getobject (context->app_hash);

					hsubmenu = CreatePopupMenu ();

					if (!hsubmenu)
						break;

					if (ctrl_id == IDC_RULES_BTN)
					{
						_app_generate_rulescontrol (hsubmenu, context->app_hash, ptr_log);
					}
					else if (ctrl_id == IDC_ALLOW_BTN)
					{
						_app_generate_timerscontrol (hsubmenu, context->app_hash);
					}

					if (GetClientRect (nmlp->hwndFrom, &rect))
					{
						ClientToScreen (nmlp->hwndFrom, (PPOINT)&rect);

						_r_wnd_recttorectangle (&rectangle, &rect);
						_r_wnd_adjustrectangletoworkingarea (&rectangle, nmlp->hwndFrom);
						_r_wnd_rectangletorect (&rect, &rectangle);

						_r_menu_popup (hsubmenu, hwnd, (PPOINT)&rect, TRUE);
					}

					DestroyMenu (hsubmenu);

					break;
				}

				case TTN_GETDISPINFO:
				{
					LPNMTTDISPINFOW lpnmdi;
					WCHAR buffer[1024] = {0};
					PR_STRING string;
					ULONG_PTR app_hash;
					INT ctrl_id;
					INT listview_id = 0;

					lpnmdi = (LPNMTTDISPINFOW)lparam;

					if ((lpnmdi->uFlags & TTF_IDISHWND) == 0)
						break;

					ctrl_id = GetDlgCtrlID ((HWND)lpnmdi->hdr.idFrom);

					if (ctrl_id == IDC_FILE_TEXT)
					{
						app_hash = _app_notify_getapp_id (hwnd);

						if (_app_getappinfobyhash (app_hash, INFO_LISTVIEW_ID, &listview_id, sizeof (listview_id)))
						{
							string = _app_gettooltipbylparam (_r_app_gethwnd (), listview_id, app_hash);

							if (string)
							{
								_r_str_copy (buffer, RTL_NUMBER_OF (buffer), string->buffer);

								_r_obj_dereference (string);
							}
						}
					}
					else if (ctrl_id == IDC_RULES_BTN)
					{
						_r_str_copy (buffer, RTL_NUMBER_OF (buffer), _r_locale_getstring (IDS_NOTIFY_TOOLTIP));
					}
					else if (ctrl_id == IDC_ALLOW_BTN)
					{
						_r_str_copy (buffer, RTL_NUMBER_OF (buffer), _r_locale_getstring (IDS_ACTION_ALLOW_HINT));
					}
					else if (ctrl_id == IDC_BLOCK_BTN)
					{
						_r_str_copy (buffer, RTL_NUMBER_OF (buffer), _r_locale_getstring (IDS_ACTION_BLOCK_HINT));
					}
					else if (ctrl_id == IDC_KILLPROCESS_BTN)
					{
						_r_str_copy (buffer, RTL_NUMBER_OF (buffer), _r_locale_getstring (IDS_ACTION_TERMINATE_HINT));
					}
					else
					{
						string = _r_ctrl_getstring (hwnd, ctrl_id);

						if (string)
						{
							_r_str_copy (buffer, RTL_NUMBER_OF (buffer), string->buffer);

							_r_obj_dereference (string);
						}
					}

					if (!_r_str_isempty2 (buffer))
						lpnmdi->lpszText = buffer;

					break;
				}
			}

			break;
		}

		case WM_COMMAND:
		{
			INT ctrl_id;

			ctrl_id = LOWORD (wparam);

			if (ctrl_id >= IDX_RULES_SPECIAL && ctrl_id <= IDX_RULES_SPECIAL + (INT)(INT_PTR)_r_obj_getlistsize (rules_list) + 1)
			{
				HANDLE hengine;
				PR_LIST rules;
				PITEM_RULE ptr_rule;
				PITEM_APP ptr_app;
				PITEM_LOG ptr_log;
				PR_STRING rule;
				ULONG_PTR rule_idx;
				ULONG_PTR app_hash;
				BOOLEAN is_remove;

				app_hash = _app_notify_getapp_id (hwnd);
				ptr_app = _app_getappitem (app_hash);

				if (!ptr_app)
					return FALSE;

				rule_idx = (ULONG_PTR)ctrl_id - IDX_RULES_SPECIAL;
				ptr_rule = _app_getrulebyid (rule_idx);

				if (!ptr_rule)
				{
					ptr_log = _app_notify_getobject (app_hash);

					if (ptr_log)
					{
						rule = _app_formataddress (ptr_log->af, 0, &ptr_log->remote_addr, ptr_log->remote_port, FMTADDR_AS_RULE);

						ptr_rule = _app_addrule (NULL, NULL, NULL, FWP_DIRECTION_OUTBOUND, FWP_ACTION_PERMIT, ptr_log->protocol, ptr_log->af);

						ptr_rule->name = _r_obj_createstring2 (&rule->sr);
						ptr_rule->rule_remote = _r_obj_createstring2 (&rule->sr);

						_app_ruleenable (ptr_rule, TRUE, FALSE);

						_r_obj_addhashtableitem (ptr_rule->apps, app_hash, NULL);

						_r_obj_dereference (rule);

						_r_queuedlock_acquireexclusive (&lock_rules);
						_r_obj_addlistitem_ex (rules_list, ptr_rule, &rule_idx);
						_r_queuedlock_releaseexclusive (&lock_rules);

						if (rule_idx != SIZE_MAX)
						{
							_app_listview_addruleitem (_r_app_gethwnd (), ptr_rule, rule_idx, TRUE);
							_app_listview_updateby_id (_r_app_gethwnd (), DATA_LISTVIEW_CURRENT, PR_UPDATE_TYPE);

							_app_profile_save (hwnd);
						}
					}

					_app_notify_freeobject (hwnd, ptr_app);

					break;
				}

				_app_notify_freeobject (hwnd, ptr_app);

				if (!(ptr_rule->is_forservices && _app_issystemhash (app_hash)))
				{
					is_remove = ptr_rule->is_enabled && _r_obj_findhashtable (ptr_rule->apps, app_hash);

					if (is_remove)
					{
						_r_obj_removehashtableitem (ptr_rule->apps, app_hash);

						if (_r_obj_isempty (ptr_rule->apps))
							_app_ruleenable (ptr_rule, FALSE, TRUE);
					}
					else
					{
						_r_obj_addhashtableitem (ptr_rule->apps, app_hash, NULL);

						_app_ruleenable (ptr_rule, TRUE, TRUE);
					}

					_app_listview_updateitemby_param (_r_app_gethwnd (), app_hash, TRUE);
					_app_listview_updateitemby_param (_r_app_gethwnd (), rule_idx, FALSE);

					if (_wfp_isfiltersinstalled ())
					{
						hengine = _wfp_getenginehandle ();

						rules = _r_obj_createlist (NULL);

						_r_obj_addlistitem (rules, ptr_rule);

						_wfp_create4filters (hengine, rules, DBG_ARG, FALSE);

						_r_obj_dereference (rules);
					}

					_app_listview_updateby_id (_r_app_gethwnd (), DATA_LISTVIEW_CURRENT, PR_UPDATE_TYPE);

					_r_obj_dereference (ptr_rule);
					_r_obj_dereference (ptr_app);

					_app_profile_save (hwnd);
				}

				return FALSE;
			}
			else if (ctrl_id >= IDX_TIMER && ctrl_id <= (IDX_TIMER + (RTL_NUMBER_OF (timer_array) - 1)))
			{
				ULONG_PTR timer_idx;
				LONG64 seconds;

				if (!_r_ctrl_isenabled (hwnd, IDC_ALLOW_BTN))
					return FALSE;

				timer_idx = (ULONG_PTR)ctrl_id - IDX_TIMER;
				seconds = timer_array[timer_idx];

				_app_notify_command (hwnd, IDC_ALLOW_BTN, seconds);

				return FALSE;
			}

			switch (ctrl_id)
			{
				case IDCANCEL: // process Esc key
				{
					DestroyWindow (hwnd);
					break;
				}

				case IDC_FILE_TEXT:
				{
					ULONG_PTR app_hash;

					// NapWall: open the program in the command center
					app_hash = _app_notify_getapp_id (hwnd);

					if (app_hash)
						_app_dashboard_openapp (app_hash);

					break;
				}

				case IDC_RULES_BTN:
				{
					_nw_alert_popup (hwnd, NW_AHIT_RULES);
					break;
				}

				case IDC_ALLOW_BTN:
				case IDC_BLOCK_BTN:
				case IDC_NEXT_BTN:
				{
					if (_r_ctrl_isenabled (hwnd, ctrl_id))
						_app_notify_command (hwnd, ctrl_id, 0);

					break;
				}

				case IDC_KILLPROCESS_BTN:
				{
					_app_notify_killprocess (hwnd);

					_r_ctrl_enable (hwnd, ctrl_id, FALSE);

					break;
				}

				case IDM_OPENRULESEDITOR:
				{
					PITEM_APP ptr_app;
					PITEM_LOG ptr_log;
					PR_STRING app_name;
					PR_STRING rule_name;
					PR_STRING rule_string;
					ULONG_PTR app_hash;

					app_hash = _app_notify_getapp_id (hwnd);
					ptr_log = _app_notify_getobject (app_hash);

					if (!ptr_log)
						break;

					app_hash = ptr_log->app_hash;
					ptr_app = _app_getappitem (app_hash);

					if (!ptr_app)
					{
						_r_obj_dereference (ptr_log);

						break;
					}

					app_name = _app_getappdisplayname (ptr_app, TRUE);

					rule_string = _app_formataddress (ptr_log->af, 0, &ptr_log->remote_addr, ptr_log->remote_port, FMTADDR_AS_RULE);

					rule_name = _r_format_string (L"%s - %s", _r_obj_getstring (app_name), _r_obj_getstring (rule_string));

					// prefilled, nothing is saved until Create rule is pressed in the command center
					_app_dashboard_newrule (app_hash, rule_name->buffer, _r_obj_getstring (rule_string), ptr_log->direction, ptr_log->protocol, ptr_log->af);

					_app_notify_freeobject (hwnd, ptr_app);

					if (app_name)
						_r_obj_dereference (app_name);

					if (rule_string)
						_r_obj_dereference (rule_string);

					_r_obj_dereference (rule_name);
					_r_obj_dereference (ptr_log);
					_r_obj_dereference (ptr_app);

					break;
				}
				case IDM_COPY: // ctrl+c
				case IDM_SELECT_ALL: // ctrl+a
				{
					static R_STRINGREF sr = PR_STRINGREF_INIT (WC_EDITW);

					PR_STRING class_name;
					HWND hedit;

					hedit = GetFocus ();

					if (!hedit)
						break;

					class_name = _r_wnd_getclassname (hedit);

					if (!class_name)
						break;

					if (_r_str_isequal (&class_name->sr, &sr, TRUE))
					{
						if (ctrl_id == IDM_COPY)
						{
							_r_wnd_sendmessage (hedit, 0, WM_COPY, 0, 0); // edit control hotkey for "ctrl+c" (issue #597)
						}
						else if (ctrl_id == IDM_SELECT_ALL)
						{
							_r_ctrl_setselection (hedit, 0, MAKELPARAM (0, -1)); // edit control hotkey for "ctrl+a"
						}
					}

					_r_obj_dereference (class_name);

					break;
				}
			}

			break;
		}
	}

	return FALSE;
}
