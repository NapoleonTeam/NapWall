// NapWall - command center (statistics engine + main window)

#pragma once

#include "dashview.h"
#include "shields.h"

// called from the log worker for every processed network event
VOID _app_dashboard_recordevent (
	_In_ PITEM_LOG ptr_log,
	_In_opt_ PITEM_APP ptr_app
);

// persist daily history into the configuration
VOID _app_dashboard_save ();

// open (or focus) the command center window
VOID _app_dashboard_show (
	_In_ HWND hparent
);

// open the command center on a page (NW_PAGE_*)
VOID _app_dashboard_showpage (
	_In_ INT page
);

// open the command center on one program's page
VOID _app_dashboard_openapp (
	_In_ ULONG_PTR app_hash
);

// open the command center rule editor with a new, prefilled rule
VOID _app_dashboard_newrule (
	_In_ ULONG_PTR app_hash,
	_In_opt_ LPCWSTR name,
	_In_opt_ LPCWSTR remote,
	_In_ FWP_DIRECTION direction,
	_In_ UINT8 protocol,
	_In_ ADDRESS_FAMILY af
);

// show a short message at the bottom of the command center (if open)
VOID _app_dashboard_toast (
	_In_ LPCWSTR text
);

// destroy window and release renderer
VOID _app_dashboard_destroy ();
