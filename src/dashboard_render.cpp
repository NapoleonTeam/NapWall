// NapWall - command center renderer ("Crimson Noir 2")
// Pure GDI+ drawing of a DASH_SNAPSHOT + DASH_UI. Records clickable regions for hit testing.
// Flat surfaces, 12px cards, one accent (crimson); steel = allowed, mint = protected, amber = waiting.

#define NOMINMAX

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cwchar>
#include <cwctype>

#include <windows.h>
#include <objidl.h>

namespace Gdiplus
{
	using std::min;
	using std::max;
}

#include <gdiplus.h>

#include "dashview.h"

#pragma comment(lib, "gdiplus.lib")

using namespace Gdiplus;

namespace
{
	ULONG_PTR g_token = 0;

	//
	// Palette (Crimson Noir 2)
	//

	const Color kGround (255, 11, 10, 12); // #0B0A0C
	const Color kChrome (255, 14, 13, 16); // #0E0D10
	const Color kChromeLine (255, 29, 27, 31); // #1D1B1F
	const Color kSurface (255, 20, 19, 22); // #141316
	const Color kRaised (255, 28, 24, 28); // #1C181C
	const Color kRaisedLine (255, 42, 36, 40); // #2A2428
	const Color kHover (255, 24, 22, 26); // #18161A
	const Color kBorder (255, 35, 32, 38); // #232026
	const Color kBorderHi (255, 46, 42, 49); // #2E2A31
	const Color kDivider (255, 33, 30, 36); // #211E24
	const Color kRowLine (255, 30, 27, 33); // #1E1B21
	const Color kSwitchOff (255, 46, 42, 49); // #2E2A31
	const Color kBarTrack (255, 38, 34, 42); // #26222A
	const Color kRingTrack (255, 34, 31, 37); // #221F25
	const Color kField (255, 18, 17, 20); // #121114
	const Color kFieldLine (255, 42, 38, 45); // #2A262D
	const Color kSeg (255, 38, 34, 42); // #26222A
	const Color kQuiet (255, 28, 26, 31); // #1C1A1F
	const Color kSysChip (255, 31, 28, 34); // #1F1C22

	const Color kInk (255, 242, 239, 241); // #F2EFF1
	const Color kInk2 (255, 163, 156, 165); // #A39CA5
	const Color kInk3 (255, 138, 131, 140); // #8A838C
	const Color kInkMono (255, 214, 209, 215); // #D6D1D7
	const Color kWhite (255, 255, 255, 255);

	const Color kCrimson (255, 229, 41, 59); // #E5293B
	const Color kCrimsonHot (255, 255, 71, 87); // #FF4757
	const Color kCrimsonInk (255, 255, 90, 104); // #FF5A68
	const Color kCrimsonSoft (255, 255, 122, 133); // #FF7A85
	const Color kCrimsonPale (255, 255, 179, 186); // #FFB3BA
	const Color kCrimsonDeep (255, 140, 28, 39); // #8C1C27
	const Color kCrimsonBar (255, 184, 31, 46); // #B81F2E
	const Color kCrimsonTint (255, 42, 20, 24); // #2A1418
	const Color kLockdownBg (255, 42, 13, 18); // #2A0D12
	const Color kPanicBg (255, 26, 14, 17); // #1A0E11
	const Color kPanicLine (255, 90, 26, 34); // #5A1A22
	const Color kCloseHover (255, 196, 32, 47); // #C4202F

	const Color kSteel (255, 143, 179, 217); // #8FB3D9
	const Color kSteelInk (255, 185, 211, 238); // #B9D3EE
	const Color kSteelBg (255, 18, 27, 36); // #121B24
	const Color kSteelTile (255, 22, 32, 43); // #16202B
	const Color kSteelLine (255, 43, 61, 80); // #2B3D50

	const Color kMint (255, 63, 208, 143); // #3FD08F
	const Color kMintInk (255, 143, 217, 182); // #8FD9B6
	const Color kMintBg (255, 20, 35, 28); // #14231C

	const Color kAmber (255, 240, 180, 41); // #F0B429
	const Color kAmberInk (255, 240, 198, 116); // #F0C674
	const Color kAmberBg (255, 42, 36, 22); // #2A2416

	const float kTitleH = 44.0f;
	const float kSideW = 232.0f;
	const float kPadX = 32.0f;
	const float kPadY = 28.0f;
	const float kGap = 16.0f;
	const float kRadius = 12.0f;

	const wchar_t *kFont = L"Segoe UI";
	const wchar_t *kFontSemi = L"Segoe UI Semibold";
	const wchar_t *kFontMono = L"Consolas";

	inline float Clampf (float v, float lo, float hi)
	{
		if (hi < lo)
			return lo;

		return std::min (std::max (v, lo), hi);
	}

	//
	// Hot regions
	//

	struct Hot
	{
		RectF r;
		int kind;
		int index;
	};

	Hot g_hot[1024];
	int g_hot_count = 0;
	float g_scroll_max[NW_PAGE_COUNT] = {0};

	void AddHot (const RectF &r, int kind, int index = -1)
	{
		if (g_hot_count < (int)_countof (g_hot))
		{
			g_hot[g_hot_count].r = r;
			g_hot[g_hot_count].kind = kind;
			g_hot[g_hot_count].index = index;

			g_hot_count += 1;
		}
	}

	//
	// Font cache
	//

	struct FontEntry
	{
		const wchar_t *family;
		int size_key;
		int style;
		Font *font;
	};

	FontEntry g_fonts[64];
	int g_font_count = 0;

	Font *GetFont (const wchar_t *family, float pixel_size, int style)
	{
		int size_key = (int)std::lround (pixel_size * 10.0f);

		for (int i = 0; i < g_font_count; i++)
		{
			if (g_fonts[i].family == family && g_fonts[i].size_key == size_key && g_fonts[i].style == style)
				return g_fonts[i].font;
		}

		FontFamily font_family (family);
		Font *font;

		if (font_family.GetLastStatus () == Ok)
		{
			font = new Font (&font_family, pixel_size, style, UnitPixel);
		}
		else
		{
			FontFamily fallback (kFont);
			font = new Font (&fallback, pixel_size, style, UnitPixel);
		}

		if (g_font_count == (int)_countof (g_fonts))
		{
			// cache full (dpi changes): drop everything
			for (int i = 0; i < g_font_count; i++)
				delete g_fonts[i].font;

			g_font_count = 0;
		}

		g_fonts[g_font_count].family = family;
		g_fonts[g_font_count].size_key = size_key;
		g_fonts[g_font_count].style = style;
		g_fonts[g_font_count].font = font;

		g_font_count += 1;

		return font;
	}

	void ClearFonts ()
	{
		for (int i = 0; i < g_font_count; i++)
			delete g_fonts[i].font;

		g_font_count = 0;
	}

	//
	// Basics
	//

	struct Ctx
	{
		Graphics *g;
		float s; // dpi scale
		float anim;
		float pulse;
		const DASH_UI *ui;
	};

	inline float S (const Ctx &c, float v)
	{
		return v * c.s;
	}

	inline Color WithAlpha (const Color &color, int alpha)
	{
		alpha = std::clamp (alpha, 0, 255);

		return Color ((BYTE)alpha, color.GetR (), color.GetG (), color.GetB ());
	}

	inline Color Mix (const Color &a, const Color &b, float t)
	{
		t = Clampf (t, 0.0f, 1.0f);

		auto L = [t] (BYTE x, BYTE y) { return (BYTE)std::lround ((float)x + ((float)y - (float)x) * t); };

		return Color (L (a.GetA (), b.GetA ()), L (a.GetR (), b.GetR ()), L (a.GetG (), b.GetG ()), L (a.GetB (), b.GetB ()));
	}

	inline bool IsHover (const Ctx &c, int kind, int index = -1)
	{
		return c.ui->hover_kind == kind && (index < 0 || c.ui->hover_index == index);
	}

	inline float Wave (const Ctx &c, float speed)
	{
		return 0.5f + 0.5f * std::sin (c.pulse * speed);
	}

	void RoundRectPath (GraphicsPath &path, RectF r, float radius)
	{
		float d = radius * 2.0f;

		d = std::min (d, std::min (r.Width, r.Height));

		path.Reset ();

		if (d <= 0.5f)
		{
			path.AddRectangle (r);
			return;
		}

		path.AddArc (r.X, r.Y, d, d, 180.0f, 90.0f);
		path.AddArc (r.GetRight () - d, r.Y, d, d, 270.0f, 90.0f);
		path.AddArc (r.GetRight () - d, r.GetBottom () - d, d, d, 0.0f, 90.0f);
		path.AddArc (r.X, r.GetBottom () - d, d, d, 90.0f, 90.0f);
		path.CloseFigure ();
	}

	void FillRound (const Ctx &c, RectF r, float radius, const Color &color)
	{
		GraphicsPath path;
		SolidBrush brush (color);

		RoundRectPath (path, r, radius);
		c.g->FillPath (&brush, &path);
	}

	// hairline border drawn inside the rect, like a css border
	void StrokeRound (const Ctx &c, RectF r, float radius, const Color &color, float width = 1.0f)
	{
		GraphicsPath path;
		float w = S (c, width);
		Pen pen (color, w);

		r.Inflate (-w / 2.0f, -w / 2.0f);

		RoundRectPath (path, r, std::max (radius - w / 2.0f, 0.0f));
		c.g->DrawPath (&pen, &path);
	}

	void Dot (const Ctx &c, float cx, float cy, float diameter, const Color &color)
	{
		SolidBrush brush (color);

		c.g->FillEllipse (&brush, cx - diameter / 2.0f, cy - diameter / 2.0f, diameter, diameter);
	}

	void HLine (const Ctx &c, float x1, float x2, float y, const Color &color)
	{
		SolidBrush brush (color);

		c.g->FillRectangle (&brush, x1, y, x2 - x1, S (c, 1.0f));
	}

	void Card (const Ctx &c, RectF r, bool is_hover = false)
	{
		float radius = S (c, kRadius);

		FillRound (c, r, radius, kSurface);
		StrokeRound (c, r, radius, is_hover ? kBorderHi : kBorder);
	}

	//
	// Text
	//

	void PrepareFormat (StringFormat &format, StringAlignment align, StringAlignment line_align, bool is_wrap)
	{
		INT flags = format.GetFormatFlags ();

		flags &= ~StringFormatFlagsLineLimit;
		flags |= StringFormatFlagsMeasureTrailingSpaces;

		if (!is_wrap)
			flags |= StringFormatFlagsNoWrap;

		format.SetFormatFlags (flags);
		format.SetAlignment (align);
		format.SetLineAlignment (line_align);
		format.SetTrimming (is_wrap ? StringTrimmingEllipsisWord : StringTrimmingEllipsisCharacter);
	}

	// single line, vertically centered in box
	void TextIn (const Ctx &c, const wchar_t *text, RectF box, float size, const Color &color, const wchar_t *family = kFont, StringAlignment align = StringAlignmentNear)
	{
		if (!text || !*text || box.Width <= 1.0f)
			return;

		Font *font = GetFont (family, S (c, size), FontStyleRegular);
		SolidBrush brush (color);
		StringFormat format (StringFormat::GenericTypographic ());

		PrepareFormat (format, align, StringAlignmentCenter, false);

		c.g->DrawString (text, -1, font, box, &format, &brush);
	}

	// wrapped text inside a box
	void TextBox (const Ctx &c, const wchar_t *text, RectF box, float size, const Color &color, const wchar_t *family = kFont)
	{
		if (!text || !*text || box.Width <= 1.0f || box.Height <= 1.0f)
			return;

		Font *font = GetFont (family, S (c, size), FontStyleRegular);
		SolidBrush brush (color);
		StringFormat format (StringFormat::GenericTypographic ());

		PrepareFormat (format, StringAlignmentNear, StringAlignmentNear, true);

		// whole lines only, so a cut never shows half a line
		format.SetFormatFlags (format.GetFormatFlags () | StringFormatFlagsLineLimit);

		c.g->DrawString (text, -1, font, box, &format, &brush);
	}

	float MeasureWidth (const Ctx &c, const wchar_t *text, float size, const wchar_t *family = kFont)
	{
		if (!text || !*text)
			return 0.0f;

		Font *font = GetFont (family, S (c, size), FontStyleRegular);
		StringFormat format (StringFormat::GenericTypographic ());
		RectF bounds;

		format.SetFormatFlags (format.GetFormatFlags () | StringFormatFlagsMeasureTrailingSpaces | StringFormatFlagsNoWrap);

		c.g->MeasureString (text, -1, font, PointF (0.0f, 0.0f), &format, &bounds);

		return bounds.Width;
	}

	// 1284 -> "1,284"
	void FormatNumber (ULONG value, wchar_t *buffer, size_t length)
	{
		wchar_t digits[32];
		size_t count;
		size_t out = 0;

		swprintf_s (digits, L"%lu", value);

		count = wcslen (digits);

		for (size_t i = 0; i < count && out + 2 < length; i++)
		{
			if (i && (count - i) % 3 == 0)
				buffer[out++] = L',';

			buffer[out++] = digits[i];
		}

		buffer[out] = 0;
	}

	ULONG Animated (const Ctx &c, ULONG value)
	{
		return (ULONG)((double)value * (double)c.anim + 0.5);
	}

	// "+7.9% vs yesterday"; false when there is no earlier data
	bool TrendText (ULONG current, ULONG previous, const wchar_t *against, wchar_t *buffer, size_t length, Color *out_tone)
	{
		if (!previous)
		{
			swprintf_s (buffer, length, L"No data for %s yet", against);
			*out_tone = kInk3;

			return false;
		}

		double change = ((double)current - (double)previous) * 100.0 / (double)previous;

		swprintf_s (buffer, length, L"%s%.1f%% vs %s", change >= 0.0 ? L"+" : L"\x2212", std::fabs (change), against);

		// more blocked = more attacks: crimson; fewer: steel
		*out_tone = (change > 0.0) ? kCrimsonSoft : (change < 0.0 ? kSteel : kInk2);

		return true;
	}

	ULONG ActiveShields (const DASH_SNAPSHOT *snap)
	{
		ULONG active = 0;

		for (int i = 0; i < NW_SHIELD_COUNT; i++)
			active += snap->shields[i] ? 1 : 0;

		return active;
	}

	//
	// Icons (20x20 design grid)
	//

	enum IconId
	{
		IcOverview,
		IcShield,
		IcApps,
		IcPulse,
		IcConsole,
		IcSettings,
		IcExit,
		IcPower,
		IcLock,
		IcKey,
		IcEye,
		IcGrid,
		IcGlobe,
		IcRadar,
		IcRefresh,
		IcSearch,
		IcArrowOut,
		IcArrowIn,
		IcNetwork,
		IcPlus,
		IcCheck,
		IcInfo,
		IcArrowLeft,
		IcArrowRight,
		IcCopy,
		IcBan
	};

	void Icon (const Ctx &c, int id, float x, float y, float size, const Color &color, float stroke = 1.7f)
	{
		float k = size / 20.0f;
		Pen pen (color, S (c, stroke) * std::max (k / c.s, 0.8f));

		pen.SetStartCap (LineCapRound);
		pen.SetEndCap (LineCapRound);
		pen.SetLineJoin (LineJoinRound);

		auto P = [&] (float px, float py) { return PointF (x + px * k, y + py * k); };
		auto R = [&] (float px, float py, float w, float h) { return RectF (x + px * k, y + py * k, w * k, h * k); };
		auto L = [&] (float x1, float y1, float x2, float y2) { c.g->DrawLine (&pen, P (x1, y1), P (x2, y2)); };
		auto Box = [&] (float px, float py, float w, float h, float r)
		{
			GraphicsPath path;

			RoundRectPath (path, R (px, py, w, h), r * k);
			c.g->DrawPath (&pen, &path);
		};

		switch (id)
		{
			case IcOverview:
			{
				Box (2.5f, 2.5f, 5.8f, 7.5f, 1.3f);
				Box (11.7f, 2.5f, 5.8f, 4.2f, 1.3f);
				Box (11.7f, 10.0f, 5.8f, 7.5f, 1.3f);
				Box (2.5f, 13.3f, 5.8f, 4.2f, 1.3f);

				break;
			}

			case IcShield:
			{
				GraphicsPath path;

				path.AddLine (P (10, 2.5f), P (15.8f, 5));
				path.AddLine (P (15.8f, 5), P (15.8f, 9.2f));
				path.AddBezier (P (15.8f, 9.2f), P (15.8f, 12.9f), P (13.3f, 16.1f), P (10, 17.1f));
				path.AddBezier (P (10, 17.1f), P (6.7f, 16.1f), P (4.2f, 12.9f), P (4.2f, 9.2f));
				path.AddLine (P (4.2f, 9.2f), P (4.2f, 5));
				path.CloseFigure ();

				c.g->DrawPath (&pen, &path);

				break;
			}

			case IcApps:
			{
				Box (2.5f, 3.3f, 15, 13.4f, 1.7f);
				L (2.5f, 7.5f, 17.5f, 7.5f);

				break;
			}

			case IcPulse:
			{
				PointF pts[] = {P (2.5f, 10), P (5.8f, 10), P (8.3f, 4.2f), P (11.7f, 15.8f), P (14.2f, 10), P (17.5f, 10)};
				c.g->DrawLines (&pen, pts, (INT)_countof (pts));

				break;
			}

			case IcConsole:
			{
				L (3.3f, 14.2f, 8.3f, 10);
				L (8.3f, 10, 3.3f, 5.8f);
				L (10, 15.8f, 16.7f, 15.8f);

				break;
			}

			case IcSettings:
			{
				c.g->DrawEllipse (&pen, R (7.5f, 7.5f, 5, 5));
				c.g->DrawEllipse (&pen, R (3.3f, 3.3f, 13.4f, 13.4f));

				break;
			}

			case IcExit:
			{
				PointF door[] = {P (12.5f, 3.3f), P (15.8f, 3.3f), P (15.8f, 16.7f), P (12.5f, 16.7f)};
				c.g->DrawLines (&pen, door, 4);

				L (8.3f, 6.7f, 5, 10);
				L (5, 10, 8.3f, 13.3f);
				L (5, 10, 13.3f, 10);

				break;
			}

			case IcPower:
			{
				L (10, 1.7f, 10, 10);
				c.g->DrawArc (&pen, R (2.5f, 3.3f, 15, 15), -50.0f, 280.0f);

				break;
			}

			case IcLock:
			{
				Box (4.2f, 9.2f, 11.6f, 8.3f, 1.7f);
				c.g->DrawArc (&pen, R (6.7f, 2.5f, 6.6f, 6.6f), 180.0f, 180.0f);
				L (6.7f, 5.8f, 6.7f, 9.2f);
				L (13.3f, 5.8f, 13.3f, 9.2f);

				break;
			}

			case IcKey:
			{
				c.g->DrawEllipse (&pen, R (2.5f, 9.2f, 7.5f, 7.5f));
				L (8.9f, 10.3f, 16.7f, 2.5f);
				L (14.2f, 5, 16.7f, 7.5f);
				L (11.9f, 7.3f, 13.6f, 9);

				break;
			}

			case IcEye:
			{
				GraphicsPath path;

				path.AddBezier (P (1.7f, 10), P (5, 4.2f), P (15, 4.2f), P (18.3f, 10));
				path.AddBezier (P (18.3f, 10), P (15, 15.8f), P (5, 15.8f), P (1.7f, 10));

				c.g->DrawPath (&pen, &path);
				c.g->DrawEllipse (&pen, R (7.5f, 7.5f, 5, 5));

				L (2.5f, 2.5f, 17.5f, 17.5f);

				break;
			}

			case IcGrid:
			{
				Box (3.3f, 3.3f, 13.4f, 13.4f, 1.2f);
				L (3.3f, 10, 16.7f, 10);
				L (10, 3.3f, 10, 16.7f);

				break;
			}

			case IcGlobe:
			{
				c.g->DrawEllipse (&pen, R (2.5f, 2.5f, 15, 15));
				c.g->DrawEllipse (&pen, R (7, 2.5f, 6, 15));
				L (2.5f, 10, 17.5f, 10);

				break;
			}

			case IcRadar:
			{
				c.g->DrawArc (&pen, R (2.5f, 2.5f, 15, 15), 200.0f, 230.0f);
				c.g->DrawArc (&pen, R (6, 6, 8, 8), 200.0f, 230.0f);
				L (2.5f, 2.5f, 17.5f, 17.5f);

				break;
			}

			case IcRefresh:
			{
				c.g->DrawArc (&pen, R (2.5f, 2.5f, 15, 15), -30.0f, 300.0f);
				L (17.5f, 2.5f, 17.5f, 6.7f);
				L (17.5f, 6.7f, 13.3f, 6.7f);

				break;
			}

			case IcSearch:
			{
				c.g->DrawEllipse (&pen, R (3.3f, 3.3f, 11.7f, 11.7f));
				L (13.3f, 13.3f, 16.7f, 16.7f);

				break;
			}

			case IcArrowOut:
			{
				L (4.2f, 15.8f, 15.8f, 4.2f);
				L (7.5f, 4.2f, 15.8f, 4.2f);
				L (15.8f, 4.2f, 15.8f, 12.5f);

				break;
			}

			case IcArrowIn:
			{
				L (15.8f, 4.2f, 4.2f, 15.8f);
				L (4.2f, 7.5f, 4.2f, 15.8f);
				L (4.2f, 15.8f, 12.5f, 15.8f);

				break;
			}

			case IcNetwork:
			{
				c.g->DrawEllipse (&pen, R (7.5f, 2, 5, 5));
				c.g->DrawEllipse (&pen, R (2, 13, 5, 5));
				c.g->DrawEllipse (&pen, R (13, 13, 5, 5));

				L (8.8f, 6.6f, 5.6f, 13.2f);
				L (11.2f, 6.6f, 14.4f, 13.2f);
				L (7, 15.5f, 13, 15.5f);

				break;
			}

			case IcPlus:
			{
				L (3.3f, 10, 16.7f, 10);
				L (10, 3.3f, 10, 16.7f);

				break;
			}

			case IcCheck:
			{
				L (4.2f, 10, 8.3f, 14.2f);
				L (8.3f, 14.2f, 15.8f, 5.8f);

				break;
			}

			case IcInfo:
			{
				c.g->DrawEllipse (&pen, R (2.5f, 2.5f, 15, 15));
				L (10, 6.7f, 10, 10.8f);
				L (10, 13.3f, 10, 13.4f);

				break;
			}

			case IcArrowLeft:
			{
				L (15.8f, 10, 4.2f, 10);
				L (9.2f, 5, 4.2f, 10);
				L (4.2f, 10, 9.2f, 15);

				break;
			}

			case IcArrowRight:
			{
				L (4.2f, 10, 15.8f, 10);
				L (10.8f, 5, 15.8f, 10);
				L (15.8f, 10, 10.8f, 15);

				break;
			}

			case IcCopy:
			{
				Box (6.7f, 6.7f, 10, 10, 1.7f);
				PointF back[] = {P (13.3f, 3.3f), P (3.3f, 3.3f), P (3.3f, 13.3f)};
				c.g->DrawLines (&pen, back, 3);

				break;
			}

			case IcBan:
			{
				c.g->DrawEllipse (&pen, R (2.5f, 2.5f, 15, 15));
				L (4.7f, 4.7f, 15.3f, 15.3f);

				break;
			}
		}
	}

	//
	// Controls
	//

	float g_knob[64] = {0};
	bool g_knob_init[64] = {false};

	// 44x24 switch, knob slides (animated per slot)
	void Toggle (const Ctx &c, float x, float y, bool is_on, int slot, bool is_hover, const Color &on_color = kCrimson)
	{
		float w = S (c, 44.0f);
		float h = S (c, 24.0f);
		float target = is_on ? 1.0f : 0.0f;
		float t = target;

		if (slot >= 0 && slot < (int)_countof (g_knob))
		{
			if (!g_knob_init[slot])
			{
				g_knob[slot] = target;
				g_knob_init[slot] = true;
			}

			g_knob[slot] += (target - g_knob[slot]) * 0.38f;

			if (std::fabs (target - g_knob[slot]) < 0.01f)
				g_knob[slot] = target;

			t = g_knob[slot];
		}

		Color off = is_hover ? Color (255, 60, 55, 64) : kSwitchOff;
		Color on = is_hover ? Mix (on_color, kWhite, 0.12f) : on_color;

		FillRound (c, RectF (x, y, w, h), h / 2.0f, Mix (off, on, t));

		float knob = S (c, 18.0f);
		float kx = x + S (c, 3.0f) + (w - knob - S (c, 6.0f)) * t;

		Dot (c, kx + knob / 2.0f, y + h / 2.0f, knob, kWhite);
	}

	// filled pill with a leading dot
	void StatusPill (const Ctx &c, RectF r, const wchar_t *text, const Color &fill, const Color &border, const Color &ink, const Color &dot, float size)
	{
		FillRound (c, r, r.Height / 2.0f, fill);

		if (border.GetValue () != fill.GetValue ())
			StrokeRound (c, r, r.Height / 2.0f, border);

		float tw = MeasureWidth (c, text, size, kFontSemi);
		float dd = S (c, 7.0f);
		float total = dd + S (c, 7.0f) + tw;
		float x = r.X + (r.Width - total) / 2.0f;

		Dot (c, x + dd / 2.0f, r.Y + r.Height / 2.0f, dd, dot);
		TextIn (c, text, RectF (x + dd + S (c, 7.0f), r.Y, tw + S (c, 4.0f), r.Height), size, ink, kFontSemi);
	}

	// keyboard key chip, returns its width
	float Kbd (const Ctx &c, const wchar_t *text, float x, float cy)
	{
		float w = MeasureWidth (c, text, 11.0f, kFontMono) + S (c, 14.0f);
		RectF r (x, cy - S (c, 10.0f), w, S (c, 20.0f));

		FillRound (c, r, S (c, 5.0f), kQuiet);
		StrokeRound (c, r, S (c, 5.0f), Color (255, 52, 48, 58));
		TextIn (c, text, r, 11.0f, kInk2, kFontMono, StringAlignmentCenter);

		return w;
	}

	enum ButtonStyle
	{
		BtnSecondary,
		BtnPrimary,
		BtnSteel,
		BtnOutline
	};

	// text button with an optional leading icon; returns its width
	float Button (const Ctx &c, float x, float y, float h, const wchar_t *label, int style, int kind, int index, int icon = -1, bool is_right = false, float size = 13.0f)
	{
		float icon_size = S (c, 16.0f);
		float tw = MeasureWidth (c, label, size, kFontSemi);
		float pad = S (c, 16.0f);
		float w = pad * 2.0f + tw + ((icon >= 0) ? icon_size + S (c, 8.0f) : 0.0f);

		if (is_right)
			x -= w;

		RectF r (x, y, w, h);
		bool is_hover = IsHover (c, kind, index);
		float radius = S (c, (h >= S (c, 44.0f)) ? 10.0f : 8.0f);
		Color ink;

		switch (style)
		{
			case BtnPrimary:
			{
				FillRound (c, r, radius, is_hover ? kCrimsonHot : kCrimson);
				ink = kWhite;
				break;
			}

			case BtnSteel:
			{
				FillRound (c, r, radius, is_hover ? Color (255, 24, 37, 50) : kSteelBg);
				StrokeRound (c, r, radius, kSteelLine);
				ink = kSteelInk;
				break;
			}

			case BtnOutline:
			{
				if (is_hover)
					FillRound (c, r, radius, kHover);

				StrokeRound (c, r, radius, kBorderHi);
				ink = kInk;
				break;
			}

			default:
			{
				FillRound (c, r, radius, is_hover ? Color (255, 36, 33, 42) : kQuiet);
				StrokeRound (c, r, radius, Color (255, 52, 48, 58));
				ink = kInk;
				break;
			}
		}

		float cx = r.X + pad;

		if (icon >= 0 && !(icon == IcArrowRight))
		{
			Icon (c, icon, cx, r.Y + (h - icon_size) / 2.0f, icon_size, ink, 2.0f);
			cx += icon_size + S (c, 8.0f);
		}

		TextIn (c, label, RectF (cx, r.Y, tw + S (c, 4.0f), h), size, ink, kFontSemi);

		// trailing arrow
		if (icon == IcArrowRight)
			Icon (c, icon, cx + tw + S (c, 8.0f), r.Y + (h - icon_size) / 2.0f, icon_size, ink, 2.2f);

		AddHot (r, kind, index);

		return w;
	}

	// title, subtitle and optional right meta; returns y where the body starts
	float PageHeader (const Ctx &c, RectF area, const wchar_t *title, const wchar_t *subtitle, const wchar_t *meta)
	{
		float meta_w = (meta && *meta) ? MeasureWidth (c, meta, 12.0f) + S (c, 8.0f) : 0.0f;

		TextIn (c, title, RectF (area.X, area.Y, area.Width, S (c, 32.0f)), 28.0f, kInk, kFontSemi);
		TextIn (c, subtitle, RectF (area.X, area.Y + S (c, 37.0f), area.Width - meta_w - S (c, 16.0f), S (c, 20.0f)), 14.0f, kInk2);

		if (meta_w > 0.0f)
			TextIn (c, meta, RectF (area.GetRight () - meta_w, area.Y + S (c, 39.0f), meta_w, S (c, 18.0f)), 12.0f, kInk3, kFont, StringAlignmentFar);

		return area.Y + S (c, 57.0f) + S (c, 20.0f);
	}

	void Scrollbar (const Ctx &c, RectF view, float content_h, float scroll)
	{
		if (content_h <= view.Height + 1.0f)
			return;

		float track_h = view.Height - S (c, 8.0f);
		float thumb_h = std::max (track_h * view.Height / content_h, S (c, 28.0f));
		float max_scroll = content_h - view.Height;
		float thumb_y = view.Y + S (c, 4.0f) + (track_h - thumb_h) * (scroll / max_scroll);

		FillRound (c, RectF (view.GetRight () - S (c, 7.0f), thumb_y, S (c, 4.0f), thumb_h), S (c, 2.0f), Color (255, 58, 53, 61));
	}

	//
	// Chrome: background, title bar, sidebar
	//

	void DrawLogo (const Ctx &c, float x, float y, float size)
	{
		float k = size / 240.0f;
		GraphicsPath path;

		auto P = [&] (float px, float py) { return PointF (x + px * k, y + py * k); };

		path.AddLine (P (120, 12), P (208, 44));
		path.AddLine (P (208, 44), P (208, 112));
		path.AddBezier (P (208, 112), P (208, 172), P (170, 216), P (120, 234));
		path.AddBezier (P (120, 234), P (70, 216), P (32, 172), P (32, 112));
		path.AddLine (P (32, 112), P (32, 44));
		path.CloseFigure ();

		SolidBrush fill (kCrimson);
		c.g->FillPath (&fill, &path);

		Pen n (kWhite, 20.0f * k);

		n.SetStartCap (LineCapRound);
		n.SetEndCap (LineCapRound);
		n.SetLineJoin (LineJoinRound);

		PointF left[] = {P (84, 170), P (84, 78), P (113, 118)};
		PointF right[] = {P (127, 132), P (156, 172), P (156, 78)};

		c.g->DrawLines (&n, left, 3);
		c.g->DrawLines (&n, right, 3);
	}

	void DrawTitleBar (const Ctx &c, const DASH_SNAPSHOT *snap, float w)
	{
		float th = S (c, kTitleH);
		RectF bar (0.0f, 0.0f, w, th);

		AddHot (bar, NW_HIT_CAPTION);

		{
			SolidBrush fill (kChrome);
			c.g->FillRectangle (&fill, bar);
		}

		HLine (c, 0.0f, w, th - S (c, 1.0f), kChromeLine);

		// brand
		DrawLogo (c, S (c, 16.0f), (th - S (c, 22.0f)) / 2.0f, S (c, 22.0f));

		float name_x = S (c, 52.0f);
		float name_w = MeasureWidth (c, L"NapWall", 14.0f, kFontSemi);

		TextIn (c, L"NapWall", RectF (name_x, 0.0f, name_w + S (c, 4.0f), th), 14.0f, kInk, kFontSemi);

		// status chip
		bool is_panic = snap->shields[NW_SHIELD_PANIC] != FALSE;
		wchar_t label[96];
		Color fill, ink, dot;
		bool has_ring = false;

		if (is_panic)
		{
			swprintf_s (label, L"Lockdown \x00B7 all traffic cut");
			fill = kCrimson;
			ink = kWhite;
			dot = kWhite;
		}
		else if (snap->is_applying)
		{
			swprintf_s (label, L"Applying rules\x2026");
			fill = kAmberBg;
			ink = kAmberInk;
			dot = kAmber;
		}
		else if (snap->is_filtering)
		{
			swprintf_s (label, L"Protected \x00B7 %lu of %d shields on", ActiveShields (snap), NW_SHIELD_COUNT);
			fill = kMintBg;
			ink = kMintInk;
			dot = kMint;
			has_ring = true;
		}
		else
		{
			swprintf_s (label, L"Filtering off \x00B7 not protected");
			fill = kQuiet;
			ink = kInk2;
			dot = kInk3;
		}

		float tw = MeasureWidth (c, label, 12.0f, kFontSemi);
		float chip_h = S (c, 26.0f);
		RectF chip (name_x + name_w + S (c, 14.0f), (th - chip_h) / 2.0f, tw + S (c, 10.0f + 7.0f + 8.0f + 12.0f), chip_h);
		bool is_hover = IsHover (c, NW_HIT_STATUS);

		FillRound (c, chip, chip_h / 2.0f, fill);

		if (is_hover)
			FillRound (c, chip, chip_h / 2.0f, Color (18, 255, 255, 255));

		float dx = chip.X + S (c, 13.5f);
		float dy = chip.Y + chip_h / 2.0f;

		if (has_ring)
			Dot (c, dx, dy, S (c, 13.0f), WithAlpha (kMint, 46));

		if (is_panic)
			Dot (c, dx, dy, S (c, 7.0f + Wave (c, 6.0f) * 5.0f), Color (70, 255, 255, 255));

		Dot (c, dx, dy, S (c, 7.0f), dot);

		TextIn (c, label, RectF (dx + S (c, 11.5f), chip.Y, tw + S (c, 4.0f), chip_h), 12.0f, ink, kFontSemi);

		AddHot (chip, NW_HIT_STATUS);

		// window buttons
		float bw = S (c, 46.0f);
		float bx = w - bw * 3.0f;

		// command palette opener
		{
			float fw = S (c, 280.0f);
			RectF field (bx - S (c, 12.0f) - fw, (th - S (c, 30.0f)) / 2.0f, fw, S (c, 30.0f));

			if (field.X > chip.GetRight () + S (c, 24.0f))
			{
				bool is_field_hover = IsHover (c, NW_HIT_ACTION, NW_ACT_PALETTE);

				FillRound (c, field, S (c, 8.0f), kField);
				StrokeRound (c, field, S (c, 8.0f), is_field_hover ? kBorderHi : kFieldLine);

				Icon (c, IcSearch, field.X + S (c, 10.0f), field.Y + S (c, 8.0f), S (c, 14.0f), kInk3, 2.0f);

				float kw = MeasureWidth (c, L"Ctrl K", 11.0f, kFontMono) + S (c, 14.0f);

				Kbd (c, L"Ctrl K", field.GetRight () - S (c, 6.0f) - kw, field.Y + field.Height / 2.0f);
				TextIn (c, L"Search or run a command", RectF (field.X + S (c, 32.0f), field.Y, field.Width - S (c, 44.0f) - kw, field.Height), 13.0f, is_field_hover ? kInk2 : kInk3);

				AddHot (field, NW_HIT_ACTION, NW_ACT_PALETTE);
			}
		}
		int kinds[] = {NW_HIT_MIN, NW_HIT_MAX, NW_HIT_CLOSE};

		for (int i = 0; i < 3; i++)
		{
			RectF r (bx + bw * (float)i, 0.0f, bw, th - S (c, 1.0f));
			bool is_btn_hover = IsHover (c, kinds[i]);
			Color color = kInk2;

			if (is_btn_hover)
			{
				SolidBrush hover (kinds[i] == NW_HIT_CLOSE ? kCloseHover : kQuiet);
				c.g->FillRectangle (&hover, r);

				color = (kinds[i] == NW_HIT_CLOSE) ? kWhite : kInk;
			}

			Pen pen (color, S (c, 1.0f));
			float cx = std::floor (r.X + r.Width / 2.0f) + 0.5f;
			float cy = std::floor (r.Y + r.Height / 2.0f) + 0.5f;
			float d = S (c, 5.0f);

			if (kinds[i] == NW_HIT_MIN)
			{
				c.g->DrawLine (&pen, cx - d, cy, cx + d, cy);
			}
			else if (kinds[i] == NW_HIT_MAX)
			{
				if (c.ui->is_maximized)
				{
					c.g->DrawRectangle (&pen, cx - d, cy - d + S (c, 2.0f), d * 2.0f - S (c, 2.0f), d * 2.0f - S (c, 2.0f));
					c.g->DrawLine (&pen, cx - d + S (c, 2.0f), cy - d, cx + d, cy - d);
					c.g->DrawLine (&pen, cx + d, cy - d, cx + d, cy + d - S (c, 2.0f));
				}
				else
				{
					c.g->DrawRectangle (&pen, cx - d, cy - d, d * 2.0f, d * 2.0f);
				}
			}
			else
			{
				c.g->DrawLine (&pen, cx - d, cy - d, cx + d, cy + d);
				c.g->DrawLine (&pen, cx + d, cy - d, cx - d, cy + d);
			}

			AddHot (r, kinds[i]);
		}
	}

	void NavItem (const Ctx &c, RectF r, int index, int icon, const wchar_t *label, const wchar_t *count, bool is_active, bool is_live)
	{
		bool is_hover = IsHover (c, NW_HIT_NAV, index);
		float radius = S (c, 8.0f);

		if (is_active)
		{
			FillRound (c, r, radius, kRaised);
			StrokeRound (c, r, radius, kRaisedLine);
		}
		else if (is_hover)
		{
			FillRound (c, r, radius, kHover);
		}

		Color color = (is_active || is_hover) ? kInk : kInk2;
		float icon_size = S (c, 18.0f);

		Icon (c, icon, r.X + S (c, 12.0f), r.Y + (r.Height - icon_size) / 2.0f, icon_size, color);

		float right_w = 0.0f;

		if (is_live)
		{
			float dx = r.GetRight () - S (c, 16.0f);
			float dy = r.Y + r.Height / 2.0f;

			Dot (c, dx, dy, S (c, 6.0f + Wave (c, 4.0f) * 6.0f), WithAlpha (kCrimsonHot, 50));
			Dot (c, dx, dy, S (c, 6.0f), kCrimsonHot);

			right_w = S (c, 28.0f);
		}
		else if (count && *count)
		{
			right_w = MeasureWidth (c, count, 12.0f) + S (c, 20.0f);

			TextIn (c, count, RectF (r.GetRight () - right_w, r.Y, right_w - S (c, 12.0f), r.Height), 12.0f, kInk3, kFont, StringAlignmentFar);
		}

		float tx = r.X + S (c, 42.0f);

		TextIn (c, label, RectF (tx, r.Y, r.GetRight () - right_w - tx, r.Height), 14.0f, color, is_active ? kFontSemi : kFont);

		AddHot (r, NW_HIT_NAV, index);
	}

	void DrawSidebar (const Ctx &c, const DASH_SNAPSHOT *snap, float h)
	{
		float top = S (c, kTitleH);
		float sw = S (c, kSideW);

		{
			SolidBrush fill (kChrome);
			c.g->FillRectangle (&fill, 0.0f, top, sw, h - top);

			SolidBrush line (kChromeLine);
			c.g->FillRectangle (&line, sw - S (c, 1.0f), top, S (c, 1.0f), h - top);
		}

		float x = S (c, 12.0f);
		float iw = sw - S (c, 24.0f) - S (c, 1.0f);
		float ih = S (c, 40.0f);
		float step = ih + S (c, 2.0f);
		float y = top + S (c, 16.0f);

		wchar_t shields_count[16];
		wchar_t apps_count[24];

		swprintf_s (shields_count, L"%lu/%d", ActiveShields (snap), NW_SHIELD_COUNT);
		FormatNumber (snap->apps_total, apps_count, _countof (apps_count));

		NavItem (c, RectF (x, y, iw, ih), NW_PAGE_OVERVIEW, IcOverview, L"Overview", NULL, c.ui->page == NW_PAGE_OVERVIEW, false);
		y += step;
		NavItem (c, RectF (x, y, iw, ih), NW_PAGE_SHIELDS, IcShield, L"Shields", shields_count, c.ui->page == NW_PAGE_SHIELDS, false);
		y += step;
		NavItem (c, RectF (x, y, iw, ih), NW_PAGE_APPS, IcApps, L"Applications", apps_count, c.ui->page == NW_PAGE_APPS || c.ui->page == NW_PAGE_APPDETAIL, false);
		y += step;
		NavItem (c, RectF (x, y, iw, ih), NW_PAGE_TRAFFIC, IcPulse, L"Live Traffic", NULL, c.ui->page == NW_PAGE_TRAFFIC, snap->live_total > 0);
		y += step;
		NavItem (c, RectF (x, y, iw, ih), NW_PAGE_NETWORK, IcNetwork, L"Network map", NULL, c.ui->page == NW_PAGE_NETWORK, false);
		y += step;
		NavItem (c, RectF (x, y, iw, ih), NW_PAGE_CONNECTIONS, IcGlobe, L"Connections", NULL, c.ui->page == NW_PAGE_CONNECTIONS, false);
		y += step;
		NavItem (c, RectF (x, y, iw, ih), NW_PAGE_RULES, IcGrid, L"Rules", NULL, c.ui->page == NW_PAGE_RULES || c.ui->page == NW_PAGE_RULEEDIT, false);
		y += ih;

		// bottom card: score + panic
		float card_h = S (c, 150.0f);
		RectF card (x, h - S (c, 16.0f) - card_h, iw, card_h);

		// system links only when they fit above the card
		float sys_h = S (c, 12.0f) * 2.0f + S (c, 1.0f) + step * 2.0f;

		if (y + sys_h + S (c, 12.0f) <= card.Y)
		{
			y += S (c, 12.0f);
			HLine (c, x + S (c, 4.0f), x + iw - S (c, 4.0f), y, kChromeLine);
			y += S (c, 13.0f);

			NavItem (c, RectF (x, y, iw, ih), NW_PAGE_SETTINGS, IcSettings, L"Settings", NULL, c.ui->page == NW_PAGE_SETTINGS, false);
			y += step;
			NavItem (c, RectF (x, y, iw, ih), NW_NAV_EXIT, IcExit, L"Exit", NULL, false, false);
		}

		if (card.Y < top + S (c, 16.0f) + step * 5.0f)
			return;

		bool is_score_hover = IsHover (c, NW_HIT_GOTO, NW_PAGE_SHIELDS);
		float pad = S (c, 14.0f);
		float inner_w = card.Width - pad * 2.0f;
		wchar_t buffer[16];

		Card (c, card, is_score_hover);

		TextIn (c, L"Security score", RectF (card.X + pad, card.Y + pad, inner_w, S (c, 24.0f)), 13.0f, kInk2);

		swprintf_s (buffer, L"%lu", Animated (c, snap->score));
		TextIn (c, buffer, RectF (card.X + pad, card.Y + pad, inner_w, S (c, 24.0f)), 20.0f, kInk, kFontSemi, StringAlignmentFar);

		RectF track (card.X + pad, card.Y + S (c, 50.0f), inner_w, S (c, 4.0f));

		FillRound (c, track, S (c, 2.0f), kBarTrack);

		float fill_w = track.Width * (float)std::min (snap->score, 100UL) / 100.0f * c.anim;

		if (fill_w > S (c, 2.0f))
			FillRound (c, RectF (track.X, track.Y, fill_w, track.Height), S (c, 2.0f), kCrimson);

		AddHot (RectF (card.X, card.Y, card.Width, S (c, 62.0f)), NW_HIT_GOTO, NW_PAGE_SHIELDS);

		// panic button
		RectF panic (card.X + pad, card.Y + S (c, 66.0f), inner_w, S (c, 44.0f));
		bool is_panic = snap->shields[NW_SHIELD_PANIC] != FALSE;
		bool is_hover = IsHover (c, NW_HIT_PANIC);
		float radius = S (c, 8.0f);
		const wchar_t *label = is_panic ? L"Lift lockdown" : L"Panic lockdown";
		Color ink;

		if (is_panic)
		{
			FillRound (c, panic, radius, is_hover ? kCrimsonHot : kCrimson);
			ink = kWhite;
		}
		else if (is_hover)
		{
			FillRound (c, panic, radius, kCrimson);
			ink = kWhite;
		}
		else
		{
			FillRound (c, panic, radius, kPanicBg);
			StrokeRound (c, panic, radius, kPanicLine);
			ink = kCrimsonInk;
		}

		float lw = MeasureWidth (c, label, 13.0f, kFontSemi);
		float icon_size = S (c, 16.0f);
		float gx = panic.X + (panic.Width - (icon_size + S (c, 8.0f) + lw)) / 2.0f;

		Icon (c, IcLock, gx, panic.Y + (panic.Height - icon_size) / 2.0f, icon_size, ink, 2.0f);
		TextIn (c, label, RectF (gx + icon_size + S (c, 8.0f), panic.Y, lw + S (c, 4.0f), panic.Height), 13.0f, ink, kFontSemi);

		AddHot (panic, NW_HIT_PANIC);

		TextIn (c, L"Ctrl+Alt+Shift+P", RectF (card.X, panic.GetBottom () + S (c, 8.0f), card.Width, S (c, 16.0f)), 11.0f, kInk3, kFontMono, StringAlignmentCenter);
	}

	//
	// Overview page
	//

	const wchar_t *kShieldNames[NW_SHIELD_COUNT] = {
		L"Firewall engine",
		L"Panic lockdown",
		L"Stealth mode",
		L"Boot guard",
		L"Worm shield",
		L"DNS guard",
		L"Telemetry blocker",
		L"Self-heal watchdog",
		L"Password lock"
	};

	const wchar_t *ScoreGrade (ULONG score)
	{
		if (score >= 90)
			return L"Fortress";

		if (score >= 70)
			return L"Hardened";

		if (score >= 50)
			return L"Guarded";

		if (score > 0)
			return L"Exposed";

		return L"Unprotected";
	}

	// next shield worth turning on, mirrors _app_shields_getscore
	void ScoreHint (const DASH_SNAPSHOT *snap, wchar_t *buffer, size_t length)
	{
		static const int order[] = {NW_SHIELD_CORE, NW_SHIELD_LOCK, NW_SHIELD_WATCHDOG, NW_SHIELD_STEALTH, NW_SHIELD_LATERAL, NW_SHIELD_DNS, NW_SHIELD_BOOT, NW_SHIELD_TELEMETRY};

		if (snap->shields[NW_SHIELD_PANIC])
		{
			swprintf_s (buffer, length, L"Lockdown is on. Every connection stays cut until you lift it.");
			return;
		}

		for (int i = 0; i < (int)_countof (order); i++)
		{
			int id = order[i];

			if (snap->shields[id])
				continue;

			ULONG gain = (id == NW_SHIELD_CORE) ? 30 : 10;

			if (snap->score < 90 && snap->score + gain >= 90)
				swprintf_s (buffer, length, L"Turn on %s to reach Fortress (90+).", kShieldNames[id]);
			else
				swprintf_s (buffer, length, L"Turn on %s to add %lu points.", kShieldNames[id], gain);

			return;
		}

		swprintf_s (buffer, length, L"Every shield that counts is on.");
	}

	void DrawScoreCard (const Ctx &c, const DASH_SNAPSHOT *snap, RectF card)
	{
		wchar_t buffer[160];
		bool is_hover = IsHover (c, NW_HIT_GOTO, NW_PAGE_SHIELDS);
		float pad = S (c, 22.0f);

		Card (c, card, is_hover);
		AddHot (card, NW_HIT_GOTO, NW_PAGE_SHIELDS);

		float d = std::min (S (c, 148.0f), std::min (card.Height - pad * 2.0f, (card.Width - pad * 2.0f) * 0.5f));

		if (d < S (c, 60.0f))
			return;

		float k = d / S (c, 148.0f);
		float cx = card.X + pad + d / 2.0f;
		float cy = card.Y + card.Height / 2.0f;
		float thickness = S (c, 10.0f) * k;
		float r = S (c, 62.0f) * k;
		RectF ring (cx - r, cy - r, r * 2.0f, r * 2.0f);

		{
			Pen track (kRingTrack, thickness);
			c.g->DrawEllipse (&track, ring);
		}

		float sweep = 360.0f * (float)std::min (snap->score, 100UL) / 100.0f * c.anim;

		if (sweep > 0.5f)
		{
			Pen arc (kCrimson, thickness);

			arc.SetStartCap (LineCapRound);
			arc.SetEndCap (LineCapRound);

			c.g->DrawArc (&arc, ring, -90.0f, sweep);
		}

		swprintf_s (buffer, L"%lu", Animated (c, snap->score));
		TextIn (c, buffer, RectF (cx - r, cy - S (c, 30.0f) * k, r * 2.0f, S (c, 46.0f) * k), 40.0f * k, kInk, kFontSemi, StringAlignmentCenter);
		TextIn (c, L"of 100", RectF (cx - r, cy + S (c, 14.0f) * k, r * 2.0f, S (c, 18.0f) * k), 12.0f * k, kInk3, kFont, StringAlignmentCenter);

		// text column
		float tx = card.X + pad + d + S (c, 24.0f);
		float tw = card.GetRight () - pad - tx;

		if (tw < S (c, 70.0f))
			return;

		float block_h = S (c, 18.0f + 10.0f + 30.0f + 10.0f + 56.0f + 6.0f + 18.0f);
		float y = std::max (cy - block_h / 2.0f, card.Y + pad);

		TextIn (c, L"Security score", RectF (tx, y, tw, S (c, 18.0f)), 13.0f, kInk2);
		y += S (c, 28.0f);

		TextIn (c, ScoreGrade (snap->score), RectF (tx, y, tw, S (c, 30.0f)), 22.0f, kInk, kFontSemi);
		y += S (c, 40.0f);

		ScoreHint (snap, buffer, _countof (buffer));
		TextBox (c, buffer, RectF (tx, y, tw, std::min (S (c, 58.0f), card.GetBottom () - pad - S (c, 24.0f) - y)), 13.0f, kInk2);
		y += S (c, 62.0f);

		y = std::min (y, card.GetBottom () - pad - S (c, 18.0f));

		float lw = MeasureWidth (c, L"Review shields \x2192", 13.0f, kFontSemi) + S (c, 4.0f);
		RectF link (tx, y, std::min (lw, tw), S (c, 18.0f));

		TextIn (c, L"Review shields \x2192", link, 13.0f, is_hover ? kCrimsonSoft : kCrimsonInk, kFontSemi);
	}

	void DrawWeekChart (const Ctx &c, const DASH_SNAPSHOT *snap, RectF card)
	{
		static const wchar_t *kDays[] = {L"Sun", L"Mon", L"Tue", L"Wed", L"Thu", L"Fri", L"Sat"};
		wchar_t buffer[48];
		wchar_t number[24];
		float pad = S (c, 22.0f);

		Card (c, card);

		ULONG week = 0;

		for (int i = 0; i < 7; i++)
			week += snap->days[i];

		FormatNumber (week, number, _countof (number));
		swprintf_s (buffer, L"%s total", number);

		RectF head (card.X + pad, card.Y + pad, card.Width - pad * 2.0f, S (c, 18.0f));

		TextIn (c, buffer, head, 13.0f, kInk2, kFont, StringAlignmentFar);
		TextIn (c, L"Blocked connections, last 7 days", RectF (head.X, head.Y, head.Width - MeasureWidth (c, buffer, 13.0f) - S (c, 16.0f), head.Height), 13.0f, kInk2);

		float label_h = S (c, 16.0f);
		RectF plot (card.X + pad, head.GetBottom () + S (c, 14.0f), card.Width - pad * 2.0f, card.GetBottom () - pad - label_h - S (c, 14.0f) - head.GetBottom () - S (c, 14.0f));

		if (plot.Height < S (c, 30.0f))
			return;

		for (int i = 1; i <= 3; i++)
			HLine (c, plot.X, plot.GetRight (), plot.Y + plot.Height * (float)i / 4.0f, kRowLine);

		ULONG peak = 0;

		for (int i = 0; i < 7; i++)
			peak = std::max (peak, snap->days[i]);

		float top = std::max ((float)peak * 1.08f, 10.0f);
		float col = plot.Width / 7.0f;
		PointF pts[7];

		for (int i = 0; i < 7; i++)
		{
			float v = (float)snap->days[6 - i] / top * c.anim;

			pts[i].X = plot.X + col * ((float)i + 0.5f);
			pts[i].Y = plot.GetBottom () - (plot.Height - S (c, 12.0f)) * v;

			int weekday = ((snap->weekday_today - (6 - i)) % 7 + 7) % 7;
			bool is_today = (i == 6);

			TextIn (c, is_today ? L"Today" : kDays[weekday], RectF (plot.X + col * (float)i, plot.GetBottom () + S (c, 14.0f), col, label_h), 12.0f, is_today ? kInk : kInk3, kFont, StringAlignmentCenter);
		}

		GraphicsPath curve;

		for (int i = 0; i < 6; i++)
		{
			float mx = (pts[i].X + pts[i + 1].X) / 2.0f;

			curve.AddBezier (pts[i], PointF (mx, pts[i].Y), PointF (mx, pts[i + 1].Y), pts[i + 1]);
		}

		{
			GraphicsPath area;

			area.AddPath (&curve, FALSE);
			area.AddLine (pts[6].X, pts[6].Y, pts[6].X, plot.GetBottom ());
			area.AddLine (pts[6].X, plot.GetBottom (), pts[0].X, plot.GetBottom ());
			area.CloseFigure ();

			LinearGradientBrush fill (PointF (0.0f, plot.Y - S (c, 1.0f)), PointF (0.0f, plot.GetBottom () + S (c, 1.0f)), WithAlpha (kCrimson, 82), WithAlpha (kCrimson, 0));
			c.g->FillPath (&fill, &area);
		}

		Pen line (kCrimson, S (c, 2.0f));

		line.SetLineJoin (LineJoinRound);
		c.g->DrawPath (&line, &curve);

		Dot (c, pts[6].X, pts[6].Y, S (c, 10.0f), kSurface);
		Dot (c, pts[6].X, pts[6].Y, S (c, 6.0f), kCrimson);
	}

	void DrawKpi (const Ctx &c, RectF card, const wchar_t *label, ULONG value, const wchar_t *delta, const Color &tone)
	{
		wchar_t buffer[32];
		float px = S (c, 20.0f);
		float py = S (c, 18.0f);
		float w = card.Width - px * 2.0f;

		Card (c, card);

		FormatNumber (Animated (c, value), buffer, _countof (buffer));

		TextIn (c, label, RectF (card.X + px, card.Y + py, w, S (c, 18.0f)), 13.0f, kInk2);
		TextIn (c, buffer, RectF (card.X + px, card.Y + py + S (c, 24.0f), w, S (c, 34.0f)), 28.0f, kInk, kFontSemi);
		TextIn (c, delta, RectF (card.X + px, card.GetBottom () - py - S (c, 16.0f), w, S (c, 16.0f)), 12.0f, tone);
	}

	void DrawTopApps (const Ctx &c, const DASH_SNAPSHOT *snap, RectF card)
	{
		wchar_t buffer[32];
		float pad = S (c, 22.0f);
		float w = card.Width - pad * 2.0f;
		bool is_link_hover = IsHover (c, NW_HIT_GOTO, NW_PAGE_TRAFFIC);

		Card (c, card);

		const wchar_t *link_text = L"Live traffic \x2192";
		float lw = MeasureWidth (c, link_text, 13.0f) + S (c, 4.0f);
		RectF link (card.GetRight () - pad - lw, card.Y + pad, lw, S (c, 18.0f));

		TextIn (c, L"Most blocked this session", RectF (card.X + pad, card.Y + pad, w - lw - S (c, 12.0f), S (c, 18.0f)), 13.0f, kInk2);
		TextIn (c, link_text, link, 13.0f, is_link_hover ? kInk : kInk2, kFont, StringAlignmentFar);

		RectF link_hot = link;

		link_hot.Inflate (S (c, 6.0f), S (c, 6.0f));
		AddHot (link_hot, NW_HIT_GOTO, NW_PAGE_TRAFFIC);

		float list_y = card.Y + pad + S (c, 18.0f) + S (c, 14.0f);

		if (!snap->top_count)
		{
			TextIn (c, L"Nothing blocked yet this session.", RectF (card.X + pad, list_y, w, S (c, 20.0f)), 13.0f, kInk3);
			return;
		}

		float row_h = std::min (S (c, 45.0f), (card.GetBottom () - pad - list_y + S (c, 14.0f)) / (float)DASH_TOP_APPS);
		ULONG peak = std::max (snap->top[0].count, 1UL);

		for (ULONG i = 0; i < snap->top_count; i++)
		{
			float y = list_y + row_h * (float)i;

			if (y + S (c, 31.0f) > card.GetBottom () - pad + S (c, 2.0f))
				break;

			FormatNumber (snap->top[i].count, buffer, _countof (buffer));

			float cw = MeasureWidth (c, buffer, 13.0f) + S (c, 4.0f);

			TextIn (c, buffer, RectF (card.X + pad, y, w, S (c, 19.0f)), 13.0f, kInk2, kFont, StringAlignmentFar);
			TextIn (c, snap->top[i].name, RectF (card.X + pad, y, w - cw - S (c, 12.0f), S (c, 19.0f)), 13.0f, kInk);

			RectF track (card.X + pad, y + S (c, 25.0f), w, S (c, 6.0f));

			FillRound (c, track, S (c, 3.0f), kRowLine);

			float fill_w = w * ((float)snap->top[i].count / (float)peak) * c.anim;

			if (fill_w > S (c, 3.0f))
				FillRound (c, RectF (track.X, track.Y, fill_w, track.Height), S (c, 3.0f), kCrimsonBar);
		}
	}

	void DrawLive (const Ctx &c, const DASH_SNAPSHOT *snap, RectF card)
	{
		wchar_t buffer[64];
		wchar_t number[24];
		float pad = S (c, 22.0f);
		float w = card.Width - pad * 2.0f;

		Card (c, card);

		float hy = card.Y + pad;

		Dot (c, card.X + pad + S (c, 3.5f), hy + S (c, 9.0f), S (c, 7.0f), kCrimsonHot);

		FormatNumber (snap->rules_total, number, _countof (number));
		swprintf_s (buffer, L"%s rules", number);

		float rw = MeasureWidth (c, buffer, 13.0f) + S (c, 4.0f);

		TextIn (c, buffer, RectF (card.X + pad, hy, w, S (c, 18.0f)), 13.0f, kInk2, kFont, StringAlignmentFar);
		TextIn (c, L"Live \x00B7 last 60 seconds", RectF (card.X + pad + S (c, 15.0f), hy, w - rw - S (c, 27.0f), S (c, 18.0f)), 13.0f, kInk2);

		float ny = hy + S (c, 18.0f) + S (c, 14.0f);

		FormatNumber (snap->live_total, number, _countof (number));

		float nw = MeasureWidth (c, number, 36.0f, kFontSemi);

		TextIn (c, number, RectF (card.X + pad, ny, nw + S (c, 6.0f), S (c, 40.0f)), 36.0f, kInk, kFontSemi);
		TextIn (c, L"blocked this minute", RectF (card.X + pad + nw + S (c, 10.0f), ny + S (c, 16.0f), w - nw - S (c, 10.0f), S (c, 20.0f)), 13.0f, kInk2);

		float foot_h = S (c, 14.0f);
		RectF bars (card.X + pad, ny + S (c, 40.0f) + S (c, 14.0f), w, card.GetBottom () - pad - foot_h - S (c, 10.0f) - (ny + S (c, 54.0f)));

		if (bars.Height > S (c, 12.0f))
		{
			ULONG peak = 1;

			for (int i = 0; i < DASH_LIVE_SECONDS; i++)
				peak = std::max (peak, snap->live[i]);

			float gap = S (c, 2.0f);
			float slot = (bars.Width + gap) / (float)DASH_LIVE_SECONDS;
			float bw = std::max (slot - gap, 1.0f);

			for (int i = 0; i < DASH_LIVE_SECONDS; i++)
			{
				ULONG v = snap->live[i];
				float bh;
				Color color;

				if (!v)
				{
					bh = S (c, 3.0f);
					color = kBarTrack;
				}
				else
				{
					bh = std::max (bars.Height * (float)v / (float)peak * c.anim, S (c, 8.0f));
					color = (i >= DASH_LIVE_SECONDS - 4) ? kCrimsonHot : kCrimsonDeep;
				}

				SolidBrush brush (color);
				c.g->FillRectangle (&brush, bars.X + slot * (float)i, bars.GetBottom () - bh, bw, bh);
			}
		}

		RectF foot (card.X + pad, card.GetBottom () - pad - foot_h, w, foot_h);

		TextIn (c, L"60s ago", foot, 11.0f, kInk3);
		TextIn (c, L"now", foot, 11.0f, kInk3, kFont, StringAlignmentFar);
	}

	void DrawOverview (const Ctx &c, const DASH_SNAPSHOT *snap, RectF area)
	{
		wchar_t subtitle[160];
		wchar_t meta[48];
		wchar_t today[24];
		SYSTEMTIME st;

		FormatNumber (snap->days[0], today, _countof (today));

		if (snap->shields[NW_SHIELD_PANIC])
		{
			swprintf_s (subtitle, L"Lockdown is on. Every connection is cut until you lift it.");
		}
		else if (!snap->is_filtering)
		{
			swprintf_s (subtitle, L"Filtering is off. Your network is exposed.");
		}
		else if (snap->days[1])
		{
			double change = ((double)snap->days[0] - (double)snap->days[1]) * 100.0 / (double)snap->days[1];

			swprintf_s (subtitle, L"%s connections blocked today, %.1f%% %s than yesterday.", today, std::fabs (change), change >= 0.0 ? L"more" : L"fewer");
		}
		else
		{
			swprintf_s (subtitle, L"%s connections blocked today.", today);
		}

		GetLocalTime (&st);
		swprintf_s (meta, L"Updated %02u:%02u:%02u", st.wHour, st.wMinute, st.wSecond);

		float top = PageHeader (c, area, L"Overview", subtitle, meta);
		float gap = S (c, kGap);
		float body = area.GetBottom () - top;
		float kpi_h = S (c, 112.0f);
		float row1_h = Clampf ((body - kpi_h - gap * 2.0f) * 0.52f, S (c, 190.0f), S (c, 270.0f));
		float bottom_h = body - row1_h - kpi_h - gap * 2.0f;

		if (bottom_h < S (c, 150.0f))
		{
			row1_h = std::max (body - kpi_h - gap, S (c, 190.0f));
			bottom_h = 0.0f;
		}

		// row 1: score + chart
		float third = (area.Width - gap * 2.0f) / 3.0f;
		float score_w = std::max (third, S (c, 300.0f));

		DrawScoreCard (c, snap, RectF (area.X, top, score_w, row1_h));
		DrawWeekChart (c, snap, RectF (area.X + score_w + gap, top, area.Width - score_w - gap, row1_h));

		// row 2: kpis
		float ky = top + row1_h + gap;
		float kw = (area.Width - gap * 3.0f) / 4.0f;
		wchar_t delta[64];
		Color tone;

		TrendText (snap->days[0], snap->days[1], L"yesterday", delta, _countof (delta), &tone);
		DrawKpi (c, RectF (area.X, ky, kw, kpi_h), L"Blocked today", snap->days[0], delta, tone);

		TrendText (snap->week_total, snap->prev_week_total, L"last week", delta, _countof (delta), &tone);
		DrawKpi (c, RectF (area.X + (kw + gap), ky, kw, kpi_h), L"This week", snap->week_total, delta, tone);

		TrendText (snap->month_total, snap->prev_month_total, L"last month", delta, _countof (delta), &tone);
		DrawKpi (c, RectF (area.X + (kw + gap) * 2.0f, ky, kw, kpi_h), L"This month", snap->month_total, delta, tone);

		{
			wchar_t allowed[24], blocked[24];

			FormatNumber (snap->apps_allowed, allowed, _countof (allowed));
			FormatNumber (snap->apps_blocked, blocked, _countof (blocked));
			swprintf_s (delta, L"%s allowed \x00B7 %s blocked", allowed, blocked);

			DrawKpi (c, RectF (area.X + (kw + gap) * 3.0f, ky, kw, kpi_h), L"Applications", snap->apps_total, delta, kInk2);
		}

		// row 3: top blocked + live
		if (bottom_h > 0.0f)
		{
			float by = ky + kpi_h + gap;
			float half = (area.Width - gap) / 2.0f;

			DrawTopApps (c, snap, RectF (area.X, by, half, bottom_h));
			DrawLive (c, snap, RectF (area.X + half + gap, by, area.Width - half - gap, bottom_h));
		}
	}

	//
	// Shields page
	//

	struct ShieldInfo
	{
		int icon;
		const wchar_t *description;
		const wchar_t *meta;
	};

	const ShieldInfo kShields[NW_SHIELD_COUNT] = {
		{IcShield, L"Core filtering through Windows Filtering Platform. Every other shield sits on top of it.", NULL},
		{IcLock, L"Cuts every connection except loopback until you lift it.", L"Ctrl+Alt+Shift+P"},
		{IcEye, L"Drops unsolicited packets instead of answering, so port scans see nothing.", L"ICMP + TCP RST suppressed"},
		{IcPower, L"Holds the network closed while Windows starts, before NapWall loads.", L"Persistent boot-time filters"},
		{IcGrid, L"Closes inbound SMB, RDP, WinRM, Telnet, VNC and discovery ports.", L"135 137-139 445 3389 5985 +7"},
		{IcGlobe, L"Only the Windows DNS client may use port 53. DNS-over-TLS on 853 is blocked.", L"svchost \x2192 :53 only"},
		{IcRadar, L"Built-in blocklist of Microsoft and vendor tracking endpoints.", L"Built-in blocklist"},
		{IcRefresh, L"Checks every 3 seconds and restores filters another program removed.", NULL},
		{IcKey, L"Asks for a password before protection is lowered, an app is allowed, or NapWall exits.", L"PBKDF2-SHA256 \x00B7 120k rounds"}
	};

	void DrawShieldCard (const Ctx &c, const DASH_SNAPSHOT *snap, int id, RectF card)
	{
		bool is_on = snap->shields[id] != FALSE;
		bool is_hover = IsHover (c, NW_HIT_SHIELD, id);
		bool is_panic = (id == NW_SHIELD_PANIC);
		bool is_hot = is_panic && is_on;
		const ShieldInfo &info = kShields[id];
		float radius = S (c, kRadius);
		float pad = S (c, 20.0f);

		FillRound (c, card, radius, is_hot ? kLockdownBg : kSurface);

		Color border = is_hot ? kCrimson : (is_hover ? kBorderHi : (is_on ? Color (255, 44, 37, 41) : kDivider));

		StrokeRound (c, card, radius, border);

		// icon tile
		float ts = S (c, 40.0f);
		RectF tile (card.X + pad, card.Y + pad, ts, ts);

		FillRound (c, tile, S (c, 10.0f), is_hot ? kCrimson : (is_on ? kCrimsonTint : kQuiet));
		Icon (c, info.icon, tile.X + S (c, 10.0f), tile.Y + S (c, 10.0f), S (c, 20.0f), is_hot ? kWhite : (is_on ? kCrimsonInk : kInk3), 1.8f);

		// name + state
		float toggle_x = card.GetRight () - pad - S (c, 44.0f);
		float tx = tile.GetRight () + S (c, 14.0f);
		float tw = toggle_x - tx - S (c, 10.0f);

		TextIn (c, kShieldNames[id], RectF (tx, tile.Y + S (c, 1.0f), tw, S (c, 21.0f)), 15.0f, kInk, kFontSemi);

		const wchar_t *state;
		Color state_color;

		if (id == NW_SHIELD_CORE && snap->is_applying)
		{
			state = L"Applying\x2026";
			state_color = kAmberInk;
		}
		else if (is_hot)
		{
			state = L"Active \x2014 traffic cut";
			state_color = kCrimsonPale;
		}
		else if (is_on)
		{
			state = L"On";
			state_color = kMintInk;
		}
		else
		{
			state = is_panic ? L"Standby" : L"Off";
			state_color = kInk3;
		}

		TextIn (c, state, RectF (tx, tile.Y + S (c, 23.0f), tw, S (c, 17.0f)), 12.0f, state_color);

		Toggle (c, toggle_x, tile.Y + S (c, 8.0f), is_on, id, is_hover, is_panic ? kCrimsonHot : kCrimson);

		// description
		float foot_y = card.GetBottom () - pad - S (c, 16.0f);
		float line_y = foot_y - S (c, 12.0f);
		float desc_y = tile.GetBottom () + S (c, 14.0f);

		TextBox (c, info.description, RectF (card.X + pad, desc_y, card.Width - pad * 2.0f, line_y - desc_y - S (c, 6.0f)), 13.0f, kInk2);

		// footer
		wchar_t meta[96];

		if (id == NW_SHIELD_CORE)
		{
			wchar_t rules[24];

			FormatNumber (snap->rules_total, rules, _countof (rules));
			swprintf_s (meta, L"WFP \x00B7 %s rules", rules);
		}
		else if (id == NW_SHIELD_WATCHDOG)
		{
			if (snap->heal_count)
				swprintf_s (meta, L"Healed %lu \x00B7 checks every 3 s", snap->heal_count);
			else
				swprintf_s (meta, L"Checks every 3 s");
		}
		else
		{
			swprintf_s (meta, L"%s", info.meta);
		}

		HLine (c, card.X + pad, card.GetRight () - pad, line_y, is_hot ? Color (255, 74, 24, 32) : kDivider);
		TextIn (c, meta, RectF (card.X + pad, foot_y, card.Width - pad * 2.0f, S (c, 16.0f)), 12.0f, kInk3, kFontMono);

		AddHot (card, NW_HIT_SHIELD, id);
	}

	void DrawShields (const Ctx &c, const DASH_SNAPSHOT *snap, RectF area)
	{
		wchar_t subtitle[128];
		wchar_t meta[96] = {0};

		swprintf_s (subtitle, L"%lu of %d on. Score %lu, rated %s.", ActiveShields (snap), NW_SHIELD_COUNT, snap->score, ScoreGrade (snap->score));

		if (snap->heal_count)
			swprintf_s (meta, L"Watchdog restored filters %lu time%s this session", snap->heal_count, snap->heal_count == 1 ? L"" : L"s");

		float top = PageHeader (c, area, L"Shields", subtitle, meta);
		float gap = S (c, kGap);
		RectF view (area.X - S (c, 12.0f), top - S (c, 4.0f), area.Width + S (c, 24.0f), area.GetBottom () - top + S (c, 4.0f));
		int cols = std::clamp ((int)((area.Width + gap) / (S (c, 280.0f) + gap)), 1, 3);
		int rows = (NW_SHIELD_COUNT + cols - 1) / cols;
		float card_w = (area.Width - gap * (float)(cols - 1)) / (float)cols;
		float card_h = S (c, 200.0f);
		float content_h = (card_h + gap) * (float)rows - gap + S (c, 8.0f);
		float scroll = std::min (c.ui->scroll[NW_PAGE_SHIELDS], std::max (content_h - view.Height, 0.0f));

		g_scroll_max[NW_PAGE_SHIELDS] = std::max (content_h - view.Height, 0.0f);

		c.g->SetClip (view, CombineModeIntersect);

		for (int i = 0; i < NW_SHIELD_COUNT; i++)
		{
			int col = i % cols;
			int row = i / cols;
			RectF card (area.X + (card_w + gap) * (float)col, top + (card_h + gap) * (float)row - scroll, card_w, card_h);

			if (card.GetBottom () < view.Y || card.Y > view.GetBottom ())
				continue;

			DrawShieldCard (c, snap, i, card);
		}

		c.g->ResetClip ();

		Scrollbar (c, view, content_h, scroll);
	}

	//
	// Applications page
	//

	void DrawApps (const Ctx &c, const DASH_SNAPSHOT *snap, RectF area)
	{
		float top = PageHeader (c, area, L"Applications", L"New programs are blocked until you allow them. Click a status to switch it.", NULL);
		float bar_h = S (c, 44.0f);

		Button (c, area.GetRight (), area.Y + S (c, 6.0f), S (c, 38.0f), L"Add program", BtnSecondary, NW_HIT_ACTION, NW_ACT_ADD_APP, IcPlus, true);

		// segmented filter (right)
		const wchar_t *labels[] = {L"All", L"Allowed", L"Blocked"};
		wchar_t counts[3][24];
		float seg_w[3];
		float seg_total = S (c, 4.0f) * 2.0f + S (c, 4.0f) * 2.0f;

		for (int i = 0; i < 3; i++)
		{
			FormatNumber (snap->filter_counts[i], counts[i], _countof (counts[i]));

			seg_w[i] = S (c, 14.0f) + MeasureWidth (c, labels[i], 13.0f) + S (c, 8.0f) + MeasureWidth (c, counts[i], 12.0f) + S (c, 14.0f);
			seg_total += seg_w[i];
		}

		RectF seg (area.GetRight () - seg_total, top, seg_total, bar_h);

		FillRound (c, seg, S (c, 10.0f), kField);
		StrokeRound (c, seg, S (c, 10.0f), kBorder);

		{
			float sx = seg.X + S (c, 4.0f);

			for (int i = 0; i < 3; i++)
			{
				RectF r (sx, seg.Y + S (c, 4.0f), seg_w[i], S (c, 36.0f));
				bool is_active = (c.ui->apps_filter == i);
				bool is_hover = IsHover (c, NW_HIT_FILTER, i);

				if (is_active)
					FillRound (c, r, S (c, 7.0f), kSeg);
				else if (is_hover)
					FillRound (c, r, S (c, 7.0f), kQuiet);

				float lw = MeasureWidth (c, labels[i], 13.0f);

				TextIn (c, labels[i], RectF (r.X + S (c, 14.0f), r.Y, lw + S (c, 4.0f), r.Height), 13.0f, is_active || is_hover ? kInk : kInk2);
				TextIn (c, counts[i], RectF (r.X + S (c, 14.0f) + lw + S (c, 8.0f), r.Y, r.GetRight () - (r.X + S (c, 14.0f) + lw + S (c, 8.0f)), r.Height), 12.0f, is_active ? kInk2 : kInk3);

				AddHot (r, NW_HIT_FILTER, i);

				sx += seg_w[i] + S (c, 4.0f);
			}
		}

		// search field (fills the rest)
		RectF search (area.X, top, seg.X - S (c, 12.0f) - area.X, bar_h);
		bool is_focus = c.ui->is_searchfocus != FALSE;
		bool is_search_hover = IsHover (c, NW_HIT_SEARCH);

		if (search.Width > S (c, 120.0f))
		{
			FillRound (c, search, S (c, 10.0f), kField);
			StrokeRound (c, search, S (c, 10.0f), is_focus ? kCrimsonInk : (is_search_hover ? kBorderHi : kFieldLine), is_focus ? 1.5f : 1.0f);

			Icon (c, IcSearch, search.X + S (c, 13.0f), search.Y + (search.Height - S (c, 18.0f)) / 2.0f, S (c, 18.0f), is_focus ? kInk2 : kInk3, 2.0f);

			float text_x = search.X + S (c, 42.0f);
			RectF text_box (text_x, search.Y, search.GetRight () - text_x - S (c, 14.0f), search.Height);

			if (c.ui->search[0])
				TextIn (c, c.ui->search, text_box, 14.0f, kInk);
			else
				TextIn (c, L"Search by name or path   Ctrl+F", text_box, 14.0f, kInk3);

			if (is_focus && std::fmod (c.pulse, 1.0f) < 0.55f)
			{
				float caret_x = text_x + (c.ui->search[0] ? MeasureWidth (c, c.ui->search, 14.0f) + S (c, 1.0f) : 0.0f);

				caret_x = std::min (caret_x, search.GetRight () - S (c, 14.0f));

				SolidBrush caret (kCrimsonHot);
				c.g->FillRectangle (&caret, caret_x, search.Y + S (c, 12.0f), S (c, 1.5f), search.Height - S (c, 24.0f));
			}

			AddHot (search, NW_HIT_SEARCH);
		}

		// list card
		float foot_h = S (c, 28.0f);
		RectF card (area.X, top + bar_h + S (c, 18.0f), area.Width, area.GetBottom () - top - bar_h - S (c, 18.0f) - foot_h);

		{
			wchar_t shown[24], total[24], foot[96];

			FormatNumber (snap->app_count, shown, _countof (shown));
			FormatNumber (snap->filter_counts[0], total, _countof (total));
			swprintf_s (foot, L"Showing %s of %s", shown, total);

			TextIn (c, foot, RectF (area.X, card.GetBottom () + S (c, 10.0f), area.Width, S (c, 16.0f)), 12.0f, kInk3);
		}

		if (card.Height < S (c, 100.0f))
			return;

		Card (c, card);

		float px = S (c, 18.0f);
		float col_gap = S (c, 14.0f);
		float tile = S (c, 40.0f);
		float pill_col = S (c, 118.0f);
		float header_h = S (c, 40.0f);
		float pill_x = card.GetRight () - px - pill_col;
		float name_x = card.X + px + tile + col_gap;

		TextIn (c, L"Program", RectF (name_x, card.Y, pill_x - name_x, header_h), 12.0f, kInk3);
		TextIn (c, L"Network", RectF (pill_x, card.Y, pill_col, header_h), 12.0f, kInk3, kFont, StringAlignmentCenter);

		RectF view (card.X + S (c, 1.0f), card.Y + header_h, card.Width - S (c, 2.0f), card.Height - header_h - S (c, 6.0f));
		float row_h = S (c, 64.0f);
		float content_h = row_h * (float)snap->app_count;
		float scroll = std::min (c.ui->scroll[NW_PAGE_APPS], std::max (content_h - view.Height, 0.0f));

		g_scroll_max[NW_PAGE_APPS] = std::max (content_h - view.Height, 0.0f);

		if (!snap->app_count)
		{
			wchar_t empty[128];

			if (c.ui->search[0])
				swprintf_s (empty, L"No programs match \x201C%s\x201D. Press Esc to clear the search.", c.ui->search);
			else
				swprintf_s (empty, L"No programs yet. They appear here as soon as they try to connect.");

			HLine (c, card.X, card.GetRight (), view.Y, kRowLine);
			TextIn (c, empty, RectF (card.X + px, view.Y, card.Width - px * 2.0f, std::min (view.Height, S (c, 120.0f))), 14.0f, kInk2, kFont, StringAlignmentCenter);

			return;
		}

		c.g->SetClip (view, CombineModeIntersect);

		ULONG first = (ULONG)std::max (0.0f, std::floor (scroll / row_h));
		ULONG last = std::min (snap->app_count, first + (ULONG)(view.Height / row_h) + 2);

		for (ULONG i = first; i < last; i++)
		{
			const DASH_APP_ROW &app = snap->apps[i];
			float ry = view.Y + row_h * (float)i - scroll;
			RectF row (card.X, ry, card.Width, row_h);
			bool is_pill_hover = IsHover (c, NW_HIT_APP_TOGGLE, (int)i);
			bool is_row_hover = IsHover (c, NW_HIT_APP_ROW, (int)i) || is_pill_hover;
			bool is_allowed = app.is_enabled != FALSE;

			if (is_row_hover)
			{
				SolidBrush hover (kHover);
				c.g->FillRectangle (&hover, row);
			}

			HLine (c, card.X, card.GetRight (), ry, kRowLine);

			// tile
			RectF t (card.X + px, ry + (row_h - tile) / 2.0f, tile, tile);
			wchar_t initial[2] = {app.name[0] ? (wchar_t)towupper (app.name[0]) : L'?', 0};

			FillRound (c, t, S (c, 10.0f), is_allowed ? kSteelTile : kCrimsonTint);
			TextIn (c, initial, t, 15.0f, is_allowed ? kSteel : kCrimsonInk, kFontSemi, StringAlignmentCenter);

			// name + system chip, path
			float avail = pill_x - col_gap - name_x;
			float chip_w = app.is_system ? MeasureWidth (c, L"System", 11.0f) + S (c, 14.0f) : 0.0f;
			float name_w = std::min (MeasureWidth (c, app.name, 14.0f, kFontSemi) + S (c, 4.0f), avail - (chip_w ? chip_w + S (c, 8.0f) : 0.0f));
			float ny = ry + S (c, 12.0f);

			TextIn (c, app.name, RectF (name_x, ny, name_w, S (c, 20.0f)), 14.0f, kInk, kFontSemi);

			if (app.is_system && chip_w > 0.0f)
			{
				RectF chip (name_x + name_w + S (c, 8.0f), ny + S (c, 1.0f), chip_w, S (c, 18.0f));

				FillRound (c, chip, S (c, 5.0f), kSysChip);
				TextIn (c, L"System", chip, 11.0f, kInk2, kFont, StringAlignmentCenter);
			}

			TextIn (c, app.path[0] ? app.path : L"\x2014", RectF (name_x, ny + S (c, 22.0f), avail, S (c, 18.0f)), 12.0f, kInk3, kFontMono);

			// status pill (click to switch)
			RectF pill (pill_x + (pill_col - S (c, 108.0f)) / 2.0f, ry + (row_h - S (c, 32.0f)) / 2.0f, S (c, 108.0f), S (c, 32.0f));

			if (is_allowed)
				StatusPill (c, pill, L"Allowed", is_pill_hover ? Color (255, 24, 37, 50) : kSteelBg, is_pill_hover ? Color (255, 60, 84, 110) : kSteelLine, kSteelInk, kSteel, 12.0f);
			else
				StatusPill (c, pill, L"Blocked", is_pill_hover ? kCrimsonHot : kCrimson, is_pill_hover ? kCrimsonHot : kCrimson, kWhite, kWhite, 12.0f);

			// hot regions only for the visible part of the row
			RectF visible_row = row;

			visible_row.Intersect (view);

			if (visible_row.Height > 1.0f)
				AddHot (visible_row, NW_HIT_APP_ROW, (int)i);

			RectF pill_hot = pill;

			pill_hot.Intersect (view);

			if (pill_hot.Height > 1.0f)
				AddHot (pill_hot, NW_HIT_APP_TOGGLE, (int)i);
		}

		c.g->ResetClip ();

		Scrollbar (c, view, content_h, scroll);
	}

	//
	// Traffic page
	//

	void DrawTraffic (const Ctx &c, const DASH_SNAPSHOT *snap, RectF area)
	{
		wchar_t subtitle[160];
		wchar_t meta[96];
		wchar_t live[24], blocked[24], allowed[24];

		FormatNumber (snap->live_total, live, _countof (live));
		FormatNumber (snap->session_blocked, blocked, _countof (blocked));
		FormatNumber (snap->session_allowed, allowed, _countof (allowed));

		swprintf_s (subtitle, L"Last %d connections, newest first. %s blocked in the past minute.", DASH_FEED_MAX, live);
		swprintf_s (meta, L"%s blocked \x00B7 %s allowed this session", blocked, allowed);

		float top = PageHeader (c, area, L"Live traffic", subtitle, meta);
		float foot_h = S (c, 28.0f);
		RectF card (area.X, top, area.Width, area.GetBottom () - top - foot_h);

		{
			wchar_t shown[24], foot[64];

			FormatNumber (snap->feed_count, shown, _countof (shown));
			swprintf_s (foot, L"Showing %s of %d", shown, DASH_FEED_MAX);

			TextIn (c, foot, RectF (area.X, card.GetBottom () + S (c, 10.0f), area.Width, S (c, 16.0f)), 12.0f, kInk3);
		}

		if (card.Height < S (c, 100.0f))
			return;

		Card (c, card);

		// grid: 84 | 96 | 1.2fr | 1.4fr | 64 | 92, gap 14, padding 18
		float px = S (c, 18.0f);
		float gap = S (c, 14.0f);
		float flex = std::max (card.Width - px * 2.0f - S (c, 84.0f + 96.0f + 64.0f + 92.0f) - gap * 5.0f, S (c, 120.0f));
		float w_time = S (c, 84.0f), w_dec = S (c, 96.0f), w_app = flex * 1.2f / 2.6f, w_remote = flex * 1.4f / 2.6f, w_proto = S (c, 64.0f), w_dir = S (c, 92.0f);
		float x_time = card.X + px;
		float x_dec = x_time + w_time + gap;
		float x_app = x_dec + w_dec + gap;
		float x_remote = x_app + w_app + gap;
		float x_proto = x_remote + w_remote + gap;
		float x_dir = x_proto + w_proto + gap;
		float header_h = S (c, 40.0f);

		TextIn (c, L"Time", RectF (x_time, card.Y, w_time, header_h), 12.0f, kInk3);
		TextIn (c, L"Decision", RectF (x_dec, card.Y, w_dec, header_h), 12.0f, kInk3);
		TextIn (c, L"Program", RectF (x_app, card.Y, w_app, header_h), 12.0f, kInk3);
		TextIn (c, L"Remote", RectF (x_remote, card.Y, w_remote, header_h), 12.0f, kInk3);
		TextIn (c, L"Proto", RectF (x_proto, card.Y, w_proto, header_h), 12.0f, kInk3);
		TextIn (c, L"Direction", RectF (x_dir, card.Y, w_dir, header_h), 12.0f, kInk3);

		RectF view (card.X + S (c, 1.0f), card.Y + header_h, card.Width - S (c, 2.0f), card.Height - header_h - S (c, 6.0f));
		float row_h = S (c, 44.0f);
		float content_h = row_h * (float)snap->feed_count;
		float scroll = std::min (c.ui->scroll[NW_PAGE_TRAFFIC], std::max (content_h - view.Height, 0.0f));

		g_scroll_max[NW_PAGE_TRAFFIC] = std::max (content_h - view.Height, 0.0f);

		if (!snap->feed_count)
		{
			const wchar_t *empty = snap->is_filtering ? L"Waiting for network events\x2026" : L"Turn on the firewall engine to start watching traffic.";

			HLine (c, card.X, card.GetRight (), view.Y, kRowLine);
			TextIn (c, empty, RectF (card.X + px, view.Y, card.Width - px * 2.0f, std::min (view.Height, S (c, 120.0f))), 14.0f, kInk2, kFont, StringAlignmentCenter);

			return;
		}

		c.g->SetClip (view, CombineModeIntersect);

		ULONG first = (ULONG)std::max (0.0f, std::floor (scroll / row_h));
		ULONG last = std::min (snap->feed_count, first + (ULONG)(view.Height / row_h) + 2);

		for (ULONG i = first; i < last; i++)
		{
			const DASH_FEED_ROW &ev = snap->feed[i];
			float ry = view.Y + row_h * (float)i - scroll;

			HLine (c, card.X, card.GetRight (), ry, kRowLine);

			TextIn (c, ev.time, RectF (x_time, ry, w_time, row_h), 12.0f, kInk2, kFontMono);

			const wchar_t *dec = ev.is_allow ? L"Allowed" : L"Blocked";
			float pw = MeasureWidth (c, dec, 12.0f, kFontSemi) + S (c, 10.0f + 6.0f + 7.0f + 10.0f);
			RectF pill (x_dec, ry + (row_h - S (c, 24.0f)) / 2.0f, std::min (pw, w_dec), S (c, 24.0f));

			FillRound (c, pill, pill.Height / 2.0f, ev.is_allow ? kSteelBg : kCrimsonTint);
			Dot (c, pill.X + S (c, 13.0f), pill.Y + pill.Height / 2.0f, S (c, 6.0f), ev.is_allow ? kSteel : kCrimsonHot);
			TextIn (c, dec, RectF (pill.X + S (c, 23.0f), pill.Y, pill.Width - S (c, 23.0f), pill.Height), 12.0f, ev.is_allow ? kSteelInk : kCrimsonSoft, kFontSemi);

			TextIn (c, ev.app, RectF (x_app, ry, w_app, row_h), 13.0f, kInk);
			TextIn (c, ev.remote, RectF (x_remote, ry, w_remote, row_h), 12.0f, kInkMono, kFontMono);
			TextIn (c, ev.proto, RectF (x_proto, ry, w_proto, row_h), 12.0f, kInk2, kFontMono);

			float icon_size = S (c, 14.0f);

			Icon (c, ev.is_inbound ? IcArrowIn : IcArrowOut, x_dir, ry + (row_h - icon_size) / 2.0f, icon_size, kInk2, 2.0f);
			TextIn (c, ev.is_inbound ? L"Inbound" : L"Outbound", RectF (x_dir + icon_size + S (c, 6.0f), ry, w_dir - icon_size - S (c, 6.0f), row_h), 12.0f, kInk2);
		}

		c.g->ResetClip ();

		Scrollbar (c, view, content_h, scroll);
	}

	void AddHotClipped (RectF r, RectF view, int kind, int index)
	{
		r.Intersect (view);

		if (r.Height > 1.0f && r.Width > 1.0f)
			AddHot (r, kind, index);
	}

	//
	// Rules page
	//

	void DrawRules (const Ctx &c, const DASH_SNAPSHOT *snap, RectF area)
	{
		wchar_t meta[64];
		ULONG on = 0;

		for (ULONG i = 0; i < snap->rule_count; i++)
		{
			if (snap->rules[i].is_enabled)
				on += 1;
		}

		swprintf_s (meta, L"%lu of %lu on", on, snap->rule_count);

		float top = PageHeader (c, area, L"Rules", L"Allow or block addresses and ports, for every program or only the ones you pick.", meta);
		float bar_h = S (c, 44.0f);

		// tabs
		const wchar_t *labels[] = {L"Your rules", L"Built-in"};
		wchar_t counts[2][24];
		float tab_w[2];
		float total = S (c, 8.0f) + S (c, 4.0f);

		for (int i = 0; i < 2; i++)
		{
			FormatNumber (snap->rule_counts[i], counts[i], _countof (counts[i]));

			tab_w[i] = S (c, 16.0f) + MeasureWidth (c, labels[i], 13.0f) + S (c, 8.0f) + MeasureWidth (c, counts[i], 12.0f) + S (c, 16.0f);
			total += tab_w[i];
		}

		RectF seg (area.X, top, total, bar_h);

		FillRound (c, seg, S (c, 10.0f), kField);
		StrokeRound (c, seg, S (c, 10.0f), kBorder);

		{
			float sx = seg.X + S (c, 4.0f);

			for (int i = 0; i < 2; i++)
			{
				RectF r (sx, seg.Y + S (c, 4.0f), tab_w[i], S (c, 36.0f));
				bool is_active = (c.ui->rules_tab == i);
				bool is_hover = IsHover (c, NW_HIT_RULE_TAB, i);

				if (is_active)
					FillRound (c, r, S (c, 7.0f), kSeg);
				else if (is_hover)
					FillRound (c, r, S (c, 7.0f), kQuiet);

				float lw = MeasureWidth (c, labels[i], 13.0f);

				TextIn (c, labels[i], RectF (r.X + S (c, 16.0f), r.Y, lw + S (c, 4.0f), r.Height), 13.0f, is_active || is_hover ? kInk : kInk2);
				TextIn (c, counts[i], RectF (r.X + S (c, 16.0f) + lw + S (c, 8.0f), r.Y, S (c, 60.0f), r.Height), 12.0f, is_active ? kInk2 : kInk3);

				AddHot (r, NW_HIT_RULE_TAB, i);

				sx += tab_w[i] + S (c, 4.0f);
			}
		}

		float new_w = Button (c, area.GetRight (), top + S (c, 3.0f), S (c, 38.0f), L"New rule", BtnPrimary, NW_HIT_ACTION, NW_ACT_NEW_RULE, IcPlus, true);

		TextIn (c, c.ui->rules_tab == 0 ? L"Click a rule to edit it, or make a new one." : L"Rules that come with NapWall. Click one to see it, switch it off if you need to.", RectF (seg.GetRight () + S (c, 18.0f), top, area.GetRight () - new_w - S (c, 16.0f) - seg.GetRight () - S (c, 18.0f), bar_h), 13.0f, kInk3);

		RectF card (area.X, top + bar_h + S (c, 18.0f), area.Width, area.GetBottom () - top - bar_h - S (c, 18.0f));

		if (card.Height < S (c, 100.0f))
			return;

		Card (c, card);

		float px = S (c, 18.0f);
		float gap = S (c, 14.0f);
		float w_toggle = S (c, 64.0f);
		float w_apps = S (c, 110.0f);
		float w_action = S (c, 96.0f);
		float x_toggle = card.GetRight () - px - w_toggle;
		float x_apps = x_toggle - gap - w_apps;
		float x_action = x_apps - gap - w_action;
		float x_name = card.X + px;
		float header_h = S (c, 40.0f);

		TextIn (c, L"Rule", RectF (x_name, card.Y, x_action - x_name, header_h), 12.0f, kInk3);
		TextIn (c, L"Action", RectF (x_action, card.Y, w_action, header_h), 12.0f, kInk3);
		TextIn (c, L"Applies to", RectF (x_apps, card.Y, w_apps, header_h), 12.0f, kInk3);
		TextIn (c, L"On", RectF (x_toggle, card.Y, w_toggle, header_h), 12.0f, kInk3, kFont, StringAlignmentFar);

		RectF view (card.X + S (c, 1.0f), card.Y + header_h, card.Width - S (c, 2.0f), card.Height - header_h - S (c, 6.0f));
		float row_h = S (c, 60.0f);
		float content_h = row_h * (float)snap->rule_count;
		float scroll = std::min (c.ui->scroll[NW_PAGE_RULES], std::max (content_h - view.Height, 0.0f));

		g_scroll_max[NW_PAGE_RULES] = std::max (content_h - view.Height, 0.0f);

		if (!snap->rule_count)
		{
			HLine (c, card.X, card.GetRight (), view.Y, kRowLine);
			TextIn (c, c.ui->rules_tab == 0 ? L"No rules of your own yet. Press New rule to make one." : L"No built-in rules were loaded.", RectF (card.X + px, view.Y, card.Width - px * 2.0f, std::min (view.Height, S (c, 120.0f))), 14.0f, kInk2, kFont, StringAlignmentCenter);

			return;
		}

		c.g->SetClip (view, CombineModeIntersect);

		ULONG first = (ULONG)std::max (0.0f, std::floor (scroll / row_h));
		ULONG last = std::min (snap->rule_count, first + (ULONG)(view.Height / row_h) + 2);

		for (ULONG i = first; i < last; i++)
		{
			const DASH_RULE_ROW &rule = snap->rules[i];
			float ry = view.Y + row_h * (float)i - scroll;
			RectF row (card.X, ry, card.Width, row_h);
			bool is_toggle_hover = IsHover (c, NW_HIT_RULE_TOGGLE, (int)i);
			bool is_hover = is_toggle_hover || IsHover (c, NW_HIT_RULE_ROW, (int)i);

			if (is_hover)
			{
				SolidBrush hover (kHover);
				c.g->FillRectangle (&hover, row);
			}

			HLine (c, card.X, card.GetRight (), ry, kRowLine);

			TextIn (c, rule.name, RectF (x_name, ry + S (c, 10.0f), x_action - gap - x_name, S (c, 20.0f)), 14.0f, rule.is_enabled ? kInk : kInk2, kFontSemi);
			TextIn (c, rule.detail[0] ? rule.detail : L"Any address", RectF (x_name, ry + S (c, 32.0f), x_action - gap - x_name, S (c, 18.0f)), 12.0f, kInk3, kFontMono);

			// action chip
			const wchar_t *act = rule.is_block ? L"Block" : L"Allow";
			RectF chip (x_action, ry + (row_h - S (c, 24.0f)) / 2.0f, MeasureWidth (c, act, 12.0f, kFontSemi) + S (c, 33.0f), S (c, 24.0f));

			FillRound (c, chip, chip.Height / 2.0f, rule.is_block ? kCrimsonTint : kSteelBg);
			Dot (c, chip.X + S (c, 13.0f), chip.Y + chip.Height / 2.0f, S (c, 6.0f), rule.is_block ? kCrimsonHot : kSteel);
			TextIn (c, act, RectF (chip.X + S (c, 23.0f), chip.Y, chip.Width - S (c, 23.0f), chip.Height), 12.0f, rule.is_block ? kCrimsonSoft : kSteelInk, kFontSemi);

			// applies to
			wchar_t apps[48];

			if (rule.app_count)
				swprintf_s (apps, rule.app_count == 1 ? L"%lu program" : L"%lu programs", rule.app_count);
			else
				wcscpy_s (apps, L"Every program");

			TextIn (c, apps, RectF (x_apps, ry, w_apps, row_h), 13.0f, kInk2);

			// toggle
			float tgx = x_toggle + w_toggle - S (c, 44.0f);
			float tgy = ry + (row_h - S (c, 24.0f)) / 2.0f;

			Toggle (c, tgx, tgy, rule.is_enabled != FALSE, -1, is_toggle_hover);

			AddHotClipped (row, view, NW_HIT_RULE_ROW, (int)i);
			AddHotClipped (RectF (tgx - S (c, 10.0f), ry, S (c, 64.0f), row_h), view, NW_HIT_RULE_TOGGLE, (int)i);
		}

		c.g->ResetClip ();

		Scrollbar (c, view, content_h, scroll);
	}

	//
	// Rule editor page
	//

	void TextField (const Ctx &c, RectF box, const wchar_t *text, const wchar_t *placeholder, int field, bool is_disabled, bool is_error, bool is_mono)
	{
		bool is_focus = !is_disabled && c.ui->edit_focus == field;
		bool is_hover = !is_disabled && IsHover (c, NW_HIT_RE_FIELD, field);
		float radius = S (c, 9.0f);
		float pad = S (c, 12.0f);
		const wchar_t *font = is_mono ? kFontMono : kFont;
		float size = is_mono ? 13.0f : 14.0f;

		FillRound (c, box, radius, is_disabled ? kSurface : kField);
		StrokeRound (c, box, radius, is_error ? kCrimsonHot : (is_focus ? kCrimsonInk : (is_hover ? kBorderHi : kFieldLine)), (is_focus || is_error) ? 1.5f : 1.0f);

		RectF inner (box.X + pad, box.Y, box.Width - pad * 2.0f, box.Height);
		float tw = text[0] ? MeasureWidth (c, text, size, font) : 0.0f;

		GraphicsState state = c.g->Save ();
		c.g->SetClip (inner, CombineModeIntersect);

		if (!text[0])
		{
			TextIn (c, placeholder, inner, 13.0f, kInk3);
		}
		else if (is_focus && tw > inner.Width - S (c, 4.0f))
		{
			// keep the end (and the caret) in view while typing
			TextIn (c, text, RectF (inner.GetRight () - S (c, 4.0f) - tw, box.Y, tw + S (c, 8.0f), box.Height), size, kInk, font);
		}
		else
		{
			TextIn (c, text, inner, size, is_disabled ? kInk2 : kInk, font);
		}

		if (is_focus && std::fmod (c.pulse, 1.0f) < 0.55f)
		{
			float caret_x = std::min (inner.X + tw + S (c, 1.0f), inner.GetRight () - S (c, 2.0f));

			SolidBrush caret (kCrimsonHot);
			c.g->FillRectangle (&caret, caret_x, box.Y + S (c, 10.0f), S (c, 1.5f), box.Height - S (c, 20.0f));
		}

		c.g->Restore (state);

		if (!is_disabled)
			AddHot (box, NW_HIT_RE_FIELD, field);
	}

	// segmented choice, returns its width
	float Segments (const Ctx &c, float x, float y, const wchar_t *const *labels, int count, int selected, int kind, bool is_disabled, int danger = -1)
	{
		float h = S (c, 36.0f);
		float pad = S (c, 16.0f);
		float total = S (c, 8.0f);
		float widths[6];

		for (int i = 0; i < count; i++)
		{
			widths[i] = MeasureWidth (c, labels[i], 13.0f, kFontSemi) + pad * 2.0f;
			total += widths[i];
		}

		RectF seg (x, y, total, h);

		FillRound (c, seg, S (c, 10.0f), kField);
		StrokeRound (c, seg, S (c, 10.0f), kBorder);

		float sx = x + S (c, 4.0f);

		for (int i = 0; i < count; i++)
		{
			RectF cell (sx, y + S (c, 4.0f), widths[i], h - S (c, 8.0f));
			bool is_on = (selected == i);
			bool is_hover = !is_disabled && IsHover (c, kind, i);
			Color fg = is_disabled ? kInk3 : kInk2;

			if (is_on)
			{
				Color bg = (i == danger) ? kCrimson : kSeg;

				if (is_disabled)
					bg = WithAlpha (bg, 120);

				FillRound (c, cell, S (c, 7.0f), bg);
				fg = (i == danger) ? kWhite : kInk;
			}
			else if (is_hover)
			{
				FillRound (c, cell, S (c, 7.0f), kQuiet);
				fg = kInk;
			}

			TextIn (c, labels[i], cell, 13.0f, fg, is_on ? kFontSemi : kFont, StringAlignmentCenter);

			if (!is_disabled)
				AddHot (cell, kind, i);

			sx += widths[i];
		}

		return total;
	}

	void DrawRuleEdit (const Ctx &c, const DASH_SNAPSHOT *snap, RectF area)
	{
		const DASH_RULE_EDIT *e = snap->edit;

		if (!e)
			return;

		bool ro = e->is_readonly != FALSE;
		float y = area.Y - S (c, 8.0f);

		// back
		{
			const wchar_t *label = L"Rules";
			float lw = MeasureWidth (c, label, 13.0f) + S (c, 30.0f);
			RectF back (area.X - S (c, 6.0f), y, lw, S (c, 32.0f));
			bool is_hover = IsHover (c, NW_HIT_RE_CANCEL, 1);

			if (is_hover)
				FillRound (c, back, S (c, 8.0f), kHover);

			Icon (c, IcArrowLeft, back.X + S (c, 6.0f), back.Y + S (c, 8.0f), S (c, 16.0f), is_hover ? kInk : kInk2, 2.0f);
			TextIn (c, label, RectF (back.X + S (c, 28.0f), back.Y, lw - S (c, 28.0f), back.Height), 13.0f, is_hover ? kInk : kInk2);

			AddHot (back, NW_HIT_RE_CANCEL, 1);

			y += S (c, 40.0f);
		}

		TextIn (c, e->is_new ? L"New rule" : (ro ? L"Built-in rule" : L"Edit rule"), RectF (area.X, y, area.Width, S (c, 36.0f)), 28.0f, kInk, kFontSemi);
		y += S (c, 38.0f);
		TextIn (c, ro ? L"This rule comes with NapWall. You can switch it on or off." : L"Allow or block addresses and ports. Leave the program list empty to cover every program.", RectF (area.X, y, area.Width, S (c, 20.0f)), 14.0f, kInk2);
		y += S (c, 36.0f);

		float bar_h = S (c, 64.0f);
		float body_bottom = area.GetBottom () - bar_h;
		float gap = S (c, 20.0f);
		float left_w = std::min (S (c, 600.0f), (area.Width - gap) * 0.58f);
		RectF form (area.X, y, left_w, body_bottom - y - S (c, 8.0f));
		RectF side (area.X + left_w + gap, y, area.Width - left_w - gap, form.Height);

		// form
		Card (c, form);

		{
			float px = form.X + S (c, 22.0f);
			float pw = form.Width - S (c, 44.0f);
			float fy = form.Y + S (c, 20.0f);
			float label_h = S (c, 22.0f);
			float box_h = S (c, 42.0f);
			float step = label_h + box_h + S (c, 16.0f);

			struct F { int field; const wchar_t *label; const wchar_t *hint; bool mono; };
			const F fields[] = {
				{NW_RE_FIELD_NAME, L"Name", L"For example: Block game updates", false},
				{NW_RE_FIELD_REMOTE, L"Remote address", L"1.2.3.4; 10.0.0.0/8; 80-443; example.com:443  (empty = any)", true},
				{NW_RE_FIELD_LOCAL, L"Local address", L"Usually empty. Same format, for this PC's side", true},
			};

			for (int i = 0; i < (int)_countof (fields); i++)
			{
				bool is_error = (e->error_field == fields[i].field);

				TextIn (c, fields[i].label, RectF (px, fy, pw, label_h), 12.0f, is_error ? kCrimsonSoft : kInk3, kFontSemi);
				TextField (c, RectF (px, fy + label_h, pw, box_h), e->fields[fields[i].field], fields[i].hint, fields[i].field, ro, is_error, fields[i].mono);

				fy += step;
			}

			static const wchar_t *protos[] = {L"Any", L"TCP", L"UDP", L"ICMP"};
			static const wchar_t *dirs[] = {L"Outbound", L"Inbound", L"Both"};
			static const wchar_t *acts[] = {L"Allow", L"Block"};

			float row_h = S (c, 52.0f);
			float lx = px;
			float sx = px + S (c, 110.0f);

			HLine (c, form.X, form.GetRight (), fy - S (c, 4.0f), kDivider);
			fy += S (c, 8.0f);

			TextIn (c, L"Protocol", RectF (lx, fy, S (c, 100.0f), S (c, 36.0f)), 13.0f, kInk2);
			Segments (c, sx, fy, protos, 4, e->protocol, NW_HIT_RE_PROTO, ro);
			fy += row_h;

			TextIn (c, L"Direction", RectF (lx, fy, S (c, 100.0f), S (c, 36.0f)), 13.0f, kInk2);
			Segments (c, sx, fy, dirs, 3, e->direction, NW_HIT_RE_DIR, ro);
			fy += row_h;

			TextIn (c, L"Action", RectF (lx, fy, S (c, 100.0f), S (c, 36.0f)), 13.0f, kInk2);
			Segments (c, sx, fy, acts, 2, e->is_block ? 1 : 0, NW_HIT_RE_ACTION, ro, 1);
			fy += row_h;

			TextIn (c, L"Turned on", RectF (lx, fy, S (c, 100.0f), S (c, 36.0f)), 13.0f, kInk2);
			Toggle (c, sx, fy + S (c, 6.0f), e->is_enabled != FALSE, 62, IsHover (c, NW_HIT_RE_ENABLE));
			AddHot (RectF (sx - S (c, 4.0f), fy, S (c, 56.0f), S (c, 36.0f)), NW_HIT_RE_ENABLE);
		}

		// programs
		Card (c, side);

		{
			float px = side.X + S (c, 20.0f);
			float pw = side.Width - S (c, 40.0f);
			float sy = side.Y + S (c, 18.0f);
			wchar_t sub[64];

			TextIn (c, L"Applies to", RectF (px, sy, pw, S (c, 22.0f)), 15.0f, kInk, kFontSemi);

			if (e->checked_count)
				swprintf_s (sub, e->checked_count == 1 ? L"%lu program" : L"%lu programs", e->checked_count);
			else
				wcscpy_s (sub, L"Every program");

			TextIn (c, sub, RectF (px, sy + S (c, 24.0f), pw, S (c, 18.0f)), 13.0f, e->checked_count ? kSteelInk : kInk2);

			if (e->checked_count && !ro)
			{
				const wchar_t *clear = L"Clear";
				float cw = MeasureWidth (c, clear, 12.0f, kFontSemi) + S (c, 20.0f);
				RectF r (side.GetRight () - S (c, 16.0f) - cw, sy + S (c, 4.0f), cw, S (c, 28.0f));
				bool is_hover = IsHover (c, NW_HIT_RE_ALLAPPS);

				if (is_hover)
					FillRound (c, r, S (c, 7.0f), kHover);

				TextIn (c, clear, r, 12.0f, is_hover ? kInk : kInk2, kFontSemi, StringAlignmentCenter);
				AddHot (r, NW_HIT_RE_ALLAPPS);
			}

			sy += S (c, 56.0f);

			TextField (c, RectF (px, sy, pw, S (c, 40.0f)), e->fields[NW_RE_FIELD_SEARCH], L"Find a program", NW_RE_FIELD_SEARCH, ro, false, false);

			sy += S (c, 52.0f);

			RectF view (side.X + S (c, 1.0f), sy, side.Width - S (c, 2.0f), side.GetBottom () - sy - S (c, 8.0f));
			float row_h = S (c, 42.0f);
			float content_h = row_h * (float)e->app_count;
			float scroll = std::min (c.ui->scroll[NW_PAGE_RULEEDIT], std::max (content_h - view.Height, 0.0f));

			g_scroll_max[NW_PAGE_RULEEDIT] = std::max (content_h - view.Height, 0.0f);

			HLine (c, side.X, side.GetRight (), view.Y, kRowLine);

			if (!e->app_count)
			{
				TextIn (c, e->fields[NW_RE_FIELD_SEARCH][0] ? L"No program matches." : L"No programs yet.", RectF (px, view.Y, pw, S (c, 60.0f)), 13.0f, kInk3, kFont, StringAlignmentCenter);
			}
			else if (view.Height > row_h)
			{
				c.g->SetClip (view, CombineModeIntersect);

				ULONG first = (ULONG)std::max (0.0f, std::floor (scroll / row_h));
				ULONG last = std::min (e->app_count, first + (ULONG)(view.Height / row_h) + 2);

				for (ULONG i = first; i < last; i++)
				{
					const DASH_EDIT_APP &app = e->apps[i];
					float ry = view.Y + row_h * (float)i - scroll;
					RectF row (side.X, ry, side.Width, row_h);
					bool is_hover = !ro && IsHover (c, NW_HIT_RE_APP, (int)i);

					if (is_hover)
					{
						SolidBrush hover (kHover);
						c.g->FillRectangle (&hover, row);
					}

					RectF box (px, ry + (row_h - S (c, 20.0f)) / 2.0f, S (c, 20.0f), S (c, 20.0f));

					if (app.is_checked)
					{
						FillRound (c, box, S (c, 5.0f), ro ? WithAlpha (kCrimson, 120) : kCrimson);
						Icon (c, IcCheck, box.X + S (c, 3.0f), box.Y + S (c, 3.0f), S (c, 14.0f), kWhite, 2.6f);
					}
					else
					{
						StrokeRound (c, box, S (c, 5.0f), Color (255, 58, 52, 57), 2.0f);
					}

					TextIn (c, app.name, RectF (box.GetRight () + S (c, 12.0f), ry, pw - S (c, 32.0f), row_h), 13.0f, app.is_checked ? kInk : kInk2);

					if (!ro)
						AddHotClipped (row, view, NW_HIT_RE_APP, (int)i);
				}

				c.g->ResetClip ();

				Scrollbar (c, view, content_h, scroll);
			}
		}

		// action bar
		{
			float by = body_bottom + S (c, 14.0f);
			float bh = S (c, 42.0f);
			float rx = area.GetRight ();

			rx -= Button (c, rx, by, bh, e->is_new ? L"Create rule" : L"Save", BtnPrimary, NW_HIT_RE_SAVE, -1, IcCheck, true, 14.0f);
			rx -= S (c, 10.0f);
			rx -= Button (c, rx, by, bh, L"Cancel", BtnSecondary, NW_HIT_RE_CANCEL, 0, -1, true, 14.0f);

			float lx = area.X;

			if (!e->is_new && !ro)
				lx += Button (c, lx, by, bh, L"Delete rule", BtnOutline, NW_HIT_RE_DELETE, -1, -1, false, 14.0f) + S (c, 16.0f);

			if (e->error[0])
			{
				Dot (c, lx + S (c, 4.0f), by + bh / 2.0f, S (c, 7.0f), kCrimsonHot);
				TextIn (c, e->error, RectF (lx + S (c, 16.0f), by, rx - S (c, 16.0f) - lx - S (c, 16.0f), bh), 13.0f, kCrimsonSoft);
			}
		}
	}
	//
	// Connections page
	//

	void DrawConnections (const Ctx &c, const DASH_SNAPSHOT *snap, RectF area)
	{
		wchar_t meta[64];
		wchar_t count[24];

		FormatNumber (snap->conn_count, count, _countof (count));
		swprintf_s (meta, L"%s open", count);

		float top = PageHeader (c, area, L"Connections", L"Every open connection on this computer right now. Click a row to open its program.", meta);
		RectF card (area.X, top, area.Width, area.GetBottom () - top);

		if (card.Height < S (c, 100.0f))
			return;

		Card (c, card);

		// grid: 1fr | 1.3fr | 1fr | 60 | 112 | 84
		float px = S (c, 18.0f);
		float gap = S (c, 14.0f);
		float flex = std::max (card.Width - px * 2.0f - S (c, 60.0f + 112.0f + 84.0f) - gap * 5.0f, S (c, 160.0f));
		float w_app = flex * 1.0f / 3.3f, w_remote = flex * 1.3f / 3.3f, w_local = flex * 1.0f / 3.3f, w_proto = S (c, 60.0f), w_state = S (c, 112.0f), w_act = S (c, 84.0f);
		float x_app = card.X + px;
		float x_remote = x_app + w_app + gap;
		float x_local = x_remote + w_remote + gap;
		float x_proto = x_local + w_local + gap;
		float x_state = x_proto + w_proto + gap;
		float x_act = x_state + w_state + gap;
		float header_h = S (c, 40.0f);

		TextIn (c, L"Program", RectF (x_app, card.Y, w_app, header_h), 12.0f, kInk3);
		TextIn (c, L"Remote", RectF (x_remote, card.Y, w_remote, header_h), 12.0f, kInk3);
		TextIn (c, L"Local", RectF (x_local, card.Y, w_local, header_h), 12.0f, kInk3);
		TextIn (c, L"Proto", RectF (x_proto, card.Y, w_proto, header_h), 12.0f, kInk3);
		TextIn (c, L"State", RectF (x_state, card.Y, w_state, header_h), 12.0f, kInk3);

		RectF view (card.X + S (c, 1.0f), card.Y + header_h, card.Width - S (c, 2.0f), card.Height - header_h - S (c, 6.0f));
		float row_h = S (c, 46.0f);
		float content_h = row_h * (float)snap->conn_count;
		float scroll = std::min (c.ui->scroll[NW_PAGE_CONNECTIONS], std::max (content_h - view.Height, 0.0f));

		g_scroll_max[NW_PAGE_CONNECTIONS] = std::max (content_h - view.Height, 0.0f);

		if (!snap->conn_count)
		{
			HLine (c, card.X, card.GetRight (), view.Y, kRowLine);
			TextIn (c, L"No open connections right now.", RectF (card.X + px, view.Y, card.Width - px * 2.0f, std::min (view.Height, S (c, 120.0f))), 14.0f, kInk2, kFont, StringAlignmentCenter);

			return;
		}

		c.g->SetClip (view, CombineModeIntersect);

		ULONG first = (ULONG)std::max (0.0f, std::floor (scroll / row_h));
		ULONG last = std::min (snap->conn_count, first + (ULONG)(view.Height / row_h) + 2);

		for (ULONG i = first; i < last; i++)
		{
			const DASH_CONN_ROW &conn = snap->conns[i];
			float ry = view.Y + row_h * (float)i - scroll;
			RectF row (card.X, ry, card.Width, row_h);
			bool is_close_hover = IsHover (c, NW_HIT_CONN_CLOSE, (int)i);
			bool is_row_hover = IsHover (c, NW_HIT_CONN_ROW, (int)i) || is_close_hover;

			if (is_row_hover)
			{
				SolidBrush hover (kHover);
				c.g->FillRectangle (&hover, row);
			}

			HLine (c, card.X, card.GetRight (), ry, kRowLine);

			TextIn (c, conn.app, RectF (x_app, ry, w_app, row_h), 13.0f, kInk);
			TextIn (c, conn.remote, RectF (x_remote, ry, w_remote, row_h), 12.0f, kInkMono, kFontMono);
			TextIn (c, conn.local, RectF (x_local, ry, w_local, row_h), 12.0f, kInk2, kFontMono);
			TextIn (c, conn.proto, RectF (x_proto, ry, w_proto, row_h), 12.0f, kInk2, kFontMono);

			bool is_live = (_wcsicmp (conn.state, L"Established") == 0);

			Dot (c, x_state + S (c, 4.0f), ry + row_h / 2.0f, S (c, 6.0f), is_live ? kMint : kInk3);
			TextIn (c, conn.state, RectF (x_state + S (c, 14.0f), ry, w_state - S (c, 14.0f), row_h), 12.0f, kInk2);

			AddHotClipped (row, view, NW_HIT_CONN_ROW, (int)i);

			if (conn.can_close)
			{
				RectF btn (x_act + w_act - S (c, 72.0f), ry + (row_h - S (c, 28.0f)) / 2.0f, S (c, 72.0f), S (c, 28.0f));

				FillRound (c, btn, S (c, 7.0f), is_close_hover ? kCrimson : kQuiet);
				StrokeRound (c, btn, S (c, 7.0f), is_close_hover ? kCrimson : kBorder, 1.0f);
				TextIn (c, L"Close", btn, 12.0f, is_close_hover ? kWhite : kInk2, kFontSemi, StringAlignmentCenter);

				AddHotClipped (btn, view, NW_HIT_CONN_CLOSE, (int)i);
			}
		}

		c.g->ResetClip ();

		Scrollbar (c, view, content_h, scroll);
	}

	//
	// Network map page
	//

	// "1.2.3.4:443" -> "1.2.3.4" + "443"
	void SplitRemote (const wchar_t *remote, wchar_t *address, size_t address_length, wchar_t *port, size_t port_length)
	{
		const wchar_t *colon = NULL;

		port[0] = 0;

		if (remote[0] == L'[')
		{
			const wchar_t *end = wcschr (remote, L']');

			wcsncpy_s (address, address_length, remote + 1, end ? (size_t)(end - remote - 1) : _TRUNCATE);

			if (end && end[1] == L':')
				wcscpy_s (port, port_length, end + 2);

			return;
		}

		colon = wcschr (remote, L':');

		if (colon && !wcschr (colon + 1, L':'))
		{
			wcsncpy_s (address, address_length, remote, (size_t)(colon - remote));
			wcscpy_s (port, port_length, colon + 1);
		}
		else
		{
			wcscpy_s (address, address_length, remote);
		}
	}

	void KeyValue (const Ctx &c, RectF row, const wchar_t *key, const wchar_t *value, const Color &value_color, const wchar_t *family = kFont)
	{
		HLine (c, row.X, row.GetRight (), row.Y, kDivider);

		float kw = S (c, 96.0f);

		TextIn (c, key, RectF (row.X, row.Y, kw, row.Height), 13.0f, kInk2);
		TextIn (c, value, RectF (row.X + kw, row.Y, row.Width - kw, row.Height), (family == kFontMono) ? 12.0f : 13.0f, value_color, family, StringAlignmentFar);
	}

	void DrawNetwork (const Ctx &c, const DASH_SNAPSHOT *snap, RectF area)
	{
		wchar_t subtitle[160];

		swprintf_s (subtitle, L"Who your programs talked to in the last %lu connections. %lu hosts, %lu blocked.", snap->feed_count, snap->net_distinct_hosts, snap->net_blocked_hosts);

		float top = PageHeader (c, area, L"Network map", subtitle, NULL);

		// legend
		{
			float lx = area.GetRight ();
			float ly = area.Y + S (c, 48.0f);
			float bw = MeasureWidth (c, L"Blocked", 12.0f) + S (c, 4.0f);

			lx -= bw;
			TextIn (c, L"Blocked", RectF (lx, ly - S (c, 8.0f), bw, S (c, 16.0f)), 12.0f, kInk2);
			lx -= S (c, 24.0f);

			Pen dash (kCrimsonHot, S (c, 2.0f));
			dash.SetDashStyle (DashStyleDash);
			c.g->DrawLine (&dash, lx, ly, lx + S (c, 18.0f), ly);

			lx -= S (c, 16.0f);

			float aw = MeasureWidth (c, L"Allowed", 12.0f) + S (c, 4.0f);

			lx -= aw;
			TextIn (c, L"Allowed", RectF (lx, ly - S (c, 8.0f), aw, S (c, 16.0f)), 12.0f, kInk2);
			lx -= S (c, 24.0f);

			SolidBrush steel (kSteel);
			c.g->FillRectangle (&steel, lx, ly - S (c, 1.0f), S (c, 18.0f), S (c, 2.0f));
		}

		float gap = S (c, kGap);
		float aside_w = S (c, 300.0f);
		RectF card (area.X, top, area.Width - aside_w - gap, area.GetBottom () - top);
		RectF aside (card.GetRight () + gap, top, aside_w, card.Height);

		Card (c, card);
		Card (c, aside);

		// graph
		float cx = card.X + card.Width * 0.5f;
		float cy = card.Y + card.Height * 0.5f;
		float r2 = Clampf (std::min (card.Height * 0.5f - S (c, 40.0f), card.Width * 0.5f - S (c, 190.0f)), S (c, 110.0f), S (c, 240.0f));
		float r1 = r2 * 0.55f;

		GraphicsState state = c.g->Save ();

		c.g->SetClip (card, CombineModeIntersect);

		{
			Pen ring (Color (255, 31, 28, 34), S (c, 1.0f));
			c.g->DrawEllipse (&ring, cx - r1, cy - r1, r1 * 2.0f, r1 * 2.0f);

			Pen outer (Color (255, 34, 31, 37), S (c, 1.0f));
			outer.SetDashStyle (DashStyleDot);
			c.g->DrawEllipse (&outer, cx - r2, cy - r2, r2 * 2.0f, r2 * 2.0f);
		}

		if (!snap->net_host_count)
		{
			TextIn (c, L"No connections yet. The map fills in as programs go online.", RectF (card.X + S (c, 20.0f), cy + S (c, 60.0f), card.Width - S (c, 40.0f), S (c, 24.0f)), 14.0f, kInk2, kFont, StringAlignmentCenter);
		}

		PointF app_pt[DASH_NET_APPS];
		float app_ang[DASH_NET_APPS];
		ULONG n = std::max (snap->net_app_count, 1UL);

		for (ULONG i = 0; i < snap->net_app_count; i++)
		{
			float a = -1.5707963f + (float)i / (float)n * 6.2831853f;

			app_ang[i] = a;
			app_pt[i] = PointF (cx + std::cos (a) * r1, cy + std::sin (a) * r1);

			Pen spoke (kBorderHi, S (c, 1.5f));
			c.g->DrawLine (&spoke, cx, cy, app_pt[i].X, app_pt[i].Y);
		}

		// host positions
		PointF host_pt[DASH_NET_HOSTS];
		float host_ang[DASH_NET_HOSTS];
		int per_app[DASH_NET_APPS] = {0};
		int per_app_total[DASH_NET_APPS] = {0};

		for (ULONG i = 0; i < snap->net_host_count; i++)
		{
			int ai = snap->net_hosts[i].app_index;

			if (ai >= 0 && ai < DASH_NET_APPS)
				per_app_total[ai] += 1;
		}

		for (ULONG i = 0; i < snap->net_host_count; i++)
		{
			int ai = std::clamp (snap->net_hosts[i].app_index, 0, DASH_NET_APPS - 1);
			int k = per_app[ai]++;
			float spread = (per_app_total[ai] > 1) ? (k == 0 ? -0.2f : 0.2f) : 0.0f;
			float a = app_ang[ai] + spread;

			host_ang[i] = a;
			host_pt[i] = PointF (cx + std::cos (a) * r2, cy + std::sin (a) * r2);

			const DASH_NET_HOST &host = snap->net_hosts[i];

			if (host.is_blocked)
			{
				Pen line (WithAlpha (kCrimsonHot, 204), S (c, 1.5f));
				line.SetDashStyle (DashStyleDash);
				c.g->DrawLine (&line, app_pt[ai], host_pt[i]);
			}
			else
			{
				Pen line (WithAlpha (kSteel, 178), S (c, 1.5f));
				c.g->DrawLine (&line, app_pt[ai], host_pt[i]);
			}
		}

		// selection
		if (snap->net_selected >= 0 && (ULONG)snap->net_selected < snap->net_host_count)
		{
			int si = snap->net_selected;
			int ai = std::clamp (snap->net_hosts[si].app_index, 0, DASH_NET_APPS - 1);
			Color sel = snap->net_hosts[si].is_blocked ? kCrimsonHot : kSteel;

			Pen line (sel, S (c, 3.0f));
			c.g->DrawLine (&line, app_pt[ai], host_pt[si]);

			Pen ring (sel, S (c, 2.0f));
			c.g->DrawEllipse (&ring, host_pt[si].X - S (c, 15.0f), host_pt[si].Y - S (c, 15.0f), S (c, 30.0f), S (c, 30.0f));

			Pen halo (WithAlpha (sel, 76), S (c, 2.0f));
			c.g->DrawEllipse (&halo, host_pt[si].X - S (c, 24.0f), host_pt[si].Y - S (c, 24.0f), S (c, 48.0f), S (c, 48.0f));
		}

		// host dots + labels
		for (ULONG i = 0; i < snap->net_host_count; i++)
		{
			const DASH_NET_HOST &host = snap->net_hosts[i];
			bool is_hover = IsHover (c, NW_HIT_HOST, (int)i);
			bool is_right = std::cos (host_ang[i]) >= 0.0f;
			wchar_t address[80], port[16];

			SplitRemote (host.remote, address, _countof (address), port, _countof (port));

			Dot (c, host_pt[i].X, host_pt[i].Y, S (c, 12.0f), host.is_blocked ? kCrimson : kSteel);

			float lw = std::min (MeasureWidth (c, address, 11.0f, kFontMono) + S (c, 4.0f), S (c, 170.0f));
			float push = S (c, ((INT)i == snap->net_selected) ? 28.0f : 14.0f);
			float lx = host_pt[i].X + std::cos (host_ang[i]) * push;
			float ly = host_pt[i].Y + std::sin (host_ang[i]) * push;
			RectF label (is_right ? lx : lx - lw, ly - S (c, 8.0f), lw, S (c, 16.0f));
			Color ink = host.is_blocked ? kCrimsonSoft : kSteelInk;

			TextIn (c, address, label, 11.0f, is_hover ? kInk : ink, kFontMono, is_right ? StringAlignmentNear : StringAlignmentFar);

			RectF hot (host_pt[i].X - S (c, 10.0f), host_pt[i].Y - S (c, 10.0f), S (c, 20.0f), S (c, 20.0f));

			AddHot (hot, NW_HIT_HOST, (int)i);
			AddHot (label, NW_HIT_HOST, (int)i);
		}

		// application nodes
		for (ULONG i = 0; i < snap->net_app_count; i++)
		{
			wchar_t initial[2] = {snap->net_apps[i].name[0] ? (wchar_t)towupper (snap->net_apps[i].name[0]) : L'?', 0};
			float d = S (c, 30.0f);

			Dot (c, app_pt[i].X, app_pt[i].Y, d, Color (255, 42, 38, 45));
			TextIn (c, initial, RectF (app_pt[i].X - d / 2.0f, app_pt[i].Y - d / 2.0f, d, d), 13.0f, kInk, kFontSemi, StringAlignmentCenter);
			TextIn (c, snap->net_apps[i].name, RectF (app_pt[i].X - S (c, 70.0f), app_pt[i].Y + S (c, 17.0f), S (c, 140.0f), S (c, 15.0f)), 11.0f, kInk2, kFont, StringAlignmentCenter);
		}

		// this pc
		{
			float r = S (c, 40.0f);
			GraphicsPath path;

			Dot (c, cx, cy, r * 2.0f, Color (255, 26, 16, 19));

			Pen rim (kCrimson, S (c, 2.0f));
			c.g->DrawEllipse (&rim, cx - r, cy - r, r * 2.0f, r * 2.0f);

			Pen screen (kInk, S (c, 2.5f));
			RoundRectPath (path, RectF (cx - S (c, 18.0f), cy - S (c, 14.0f), S (c, 36.0f), S (c, 24.0f)), S (c, 3.0f));
			c.g->DrawPath (&screen, &path);

			screen.SetStartCap (LineCapRound);
			screen.SetEndCap (LineCapRound);
			c.g->DrawLine (&screen, cx - S (c, 8.0f), cy + S (c, 16.0f), cx + S (c, 8.0f), cy + S (c, 16.0f));

			TextIn (c, L"This PC", RectF (cx - S (c, 60.0f), cy + r + S (c, 8.0f), S (c, 120.0f), S (c, 16.0f)), 12.0f, kInk, kFontSemi, StringAlignmentCenter);
		}

		c.g->Restore (state);

		// detail panel
		float pad = S (c, 22.0f);
		float x = aside.X + pad;
		float w = aside.Width - pad * 2.0f;
		float y = aside.Y + pad;

		if (snap->net_selected < 0 || (ULONG)snap->net_selected >= snap->net_host_count)
		{
			TextBox (c, L"Pick a host on the map to see what tried to reach it.", RectF (x, y, w, S (c, 60.0f)), 13.0f, kInk2);
			return;
		}

		const DASH_NET_HOST &host = snap->net_hosts[snap->net_selected];
		wchar_t buffer[128], address[80], port[16];

		SplitRemote (host.remote, address, _countof (address), port, _countof (port));

		{
			ULONG shown = host.is_blocked ? host.blocked : host.count - host.blocked;

			swprintf_s (buffer, L"%s %lu time%s", host.is_blocked ? L"Blocked" : L"Allowed", shown, shown == 1 ? L"" : L"s");

			float pw = MeasureWidth (c, buffer, 12.0f, kFontSemi) + S (c, 10.0f + 6.0f + 7.0f + 10.0f);
			RectF pill (x, y, std::min (pw, w), S (c, 24.0f));

			FillRound (c, pill, pill.Height / 2.0f, host.is_blocked ? kCrimsonTint : kSteelBg);
			Dot (c, pill.X + S (c, 13.0f), pill.Y + pill.Height / 2.0f, S (c, 6.0f), host.is_blocked ? kCrimsonHot : kSteel);
			TextIn (c, buffer, RectF (pill.X + S (c, 23.0f), pill.Y, pill.Width - S (c, 23.0f), pill.Height), 12.0f, host.is_blocked ? kCrimsonSoft : kSteelInk, kFontSemi);

			y += S (c, 24.0f) + S (c, 14.0f);
		}

		TextIn (c, address, RectF (x, y, w, S (c, 26.0f)), 18.0f, kInk, kFontMono);
		y += S (c, 30.0f);

		swprintf_s (buffer, L"Reached by %s", host.app);
		TextIn (c, buffer, RectF (x, y, w, S (c, 18.0f)), 13.0f, kInk2);
		y += S (c, 18.0f) + S (c, 14.0f);

		float row_h = S (c, 40.0f);

		swprintf_s (buffer, L"%s \x00B7 %s \x00B7 %s", port[0] ? port : L"\x2014", host.proto, host.is_inbound ? L"in" : L"out");
		KeyValue (c, RectF (x, y, w, row_h), L"Port", buffer, kInk, kFontMono);
		y += row_h;

		KeyValue (c, RectF (x, y, w, row_h), L"Program", host.app, kInk);
		y += row_h;

		swprintf_s (buffer, L"%lu (%lu blocked)", host.count, host.blocked);
		KeyValue (c, RectF (x, y, w, row_h), L"Attempts", buffer, kInk);
		y += row_h;

		KeyValue (c, RectF (x, y, w, row_h), L"Decision", host.is_blocked ? L"Mostly blocked" : L"Mostly allowed", host.is_blocked ? kCrimsonSoft : kSteelInk);
		y += row_h;

		KeyValue (c, RectF (x, y, w, row_h), L"Last attempt", host.last_time, kInk, kFontMono);
		y += row_h;

		// actions
		float by = aside.GetBottom () - pad - S (c, 42.0f);

		if (by > y + S (c, 8.0f))
		{
			float half = (w - S (c, 10.0f)) / 2.0f;

			RectF open (x, by, half, S (c, 42.0f));
			RectF copy (x + half + S (c, 10.0f), by, half, S (c, 42.0f));
			bool is_open_hover = IsHover (c, NW_HIT_ACTION, NW_ACT_HOST_APP);
			bool is_copy_hover = IsHover (c, NW_HIT_ACTION, NW_ACT_COPY_HOST);

			FillRound (c, open, S (c, 9.0f), is_open_hover ? Color (255, 24, 37, 50) : kSteelBg);
			StrokeRound (c, open, S (c, 9.0f), kSteelLine);
			TextIn (c, L"Open program", open, 13.0f, kSteelInk, kFontSemi, StringAlignmentCenter);
			AddHot (open, NW_HIT_ACTION, NW_ACT_HOST_APP);

			FillRound (c, copy, S (c, 9.0f), is_copy_hover ? kHover : kSurface);
			StrokeRound (c, copy, S (c, 9.0f), kBorderHi);
			TextIn (c, L"Copy address", copy, 13.0f, kInk, kFontSemi, StringAlignmentCenter);
			AddHot (copy, NW_HIT_ACTION, NW_ACT_COPY_HOST);
		}
	}

	//
	// Application detail page
	//

	void DrawAppDetail (const Ctx &c, const DASH_SNAPSHOT *snap, RectF area)
	{
		// list column spans the full content height, like a mail client
		RectF column (area.X - S (c, kPadX), area.Y - S (c, kPadY), S (c, 330.0f), area.Height + S (c, kPadY) * 2.0f);

		HLine (c, column.GetRight () - S (c, 1.0f), column.GetRight (), column.Y, kChromeLine);

		{
			SolidBrush line (kChromeLine);
			c.g->FillRectangle (&line, column.GetRight () - S (c, 1.0f), column.Y, S (c, 1.0f), column.Height);
		}

		float cx = column.X + S (c, 14.0f);
		float cw = column.Width - S (c, 28.0f) - S (c, 1.0f);
		float y = column.Y + S (c, 18.0f);

		// back
		{
			const wchar_t *label = L"Applications";
			float lw = MeasureWidth (c, label, 13.0f) + S (c, 30.0f);
			RectF back (cx, y, lw, S (c, 32.0f));
			bool is_hover = IsHover (c, NW_HIT_BACK);

			if (is_hover)
				FillRound (c, back, S (c, 8.0f), kHover);

			Icon (c, IcArrowLeft, back.X + S (c, 6.0f), back.Y + S (c, 8.0f), S (c, 16.0f), is_hover ? kInk : kInk2, 2.0f);
			TextIn (c, label, RectF (back.X + S (c, 28.0f), back.Y, lw - S (c, 28.0f), back.Height), 13.0f, is_hover ? kInk : kInk2);

			AddHot (back, NW_HIT_BACK);

			wchar_t count[48];

			swprintf_s (count, L"%lu shown", snap->app_count);
			TextIn (c, count, RectF (cx, y, cw - S (c, 6.0f), S (c, 32.0f)), 12.0f, kInk3, kFont, StringAlignmentFar);

			y += S (c, 44.0f);
		}

		RectF view (column.X, y, column.Width - S (c, 1.0f), column.GetBottom () - y - S (c, 8.0f));
		float row_h = S (c, 58.0f);
		float content_h = row_h * (float)snap->app_count;
		float scroll = std::min (c.ui->scroll[NW_PAGE_APPDETAIL], std::max (content_h - view.Height, 0.0f));

		g_scroll_max[NW_PAGE_APPDETAIL] = std::max (content_h - view.Height, 0.0f);

		c.g->SetClip (view, CombineModeIntersect);

		ULONG first = (ULONG)std::max (0.0f, std::floor (scroll / row_h));
		ULONG last = std::min (snap->app_count, first + (ULONG)(view.Height / row_h) + 2);

		for (ULONG i = first; i < last; i++)
		{
			const DASH_APP_ROW &app = snap->apps[i];
			RectF row (cx, view.Y + row_h * (float)i - scroll, cw, row_h - S (c, 4.0f));
			bool is_sel = ((INT)i == snap->detail_row);
			bool is_hover = IsHover (c, NW_HIT_DETAIL_ROW, (int)i);
			bool is_allowed = app.is_enabled != FALSE;

			if (is_sel)
			{
				FillRound (c, row, S (c, 10.0f), kRaised);
				StrokeRound (c, row, S (c, 10.0f), kRaisedLine);
			}
			else if (is_hover)
			{
				FillRound (c, row, S (c, 10.0f), kHover);
			}

			float ts = S (c, 36.0f);
			RectF tile (row.X + S (c, 12.0f), row.Y + (row.Height - ts) / 2.0f, ts, ts);
			wchar_t initial[2] = {app.name[0] ? (wchar_t)towupper (app.name[0]) : L'?', 0};

			FillRound (c, tile, S (c, 9.0f), is_allowed ? kSteelTile : kCrimsonTint);
			TextIn (c, initial, tile, 14.0f, is_allowed ? kSteel : kCrimsonInk, kFontSemi, StringAlignmentCenter);

			float tx = tile.GetRight () + S (c, 12.0f);
			float tw = row.GetRight () - S (c, 24.0f) - tx;

			TextIn (c, app.name, RectF (tx, row.Y + S (c, 8.0f), tw, S (c, 20.0f)), 14.0f, kInk, kFontSemi);
			TextIn (c, is_allowed ? L"Allowed" : L"Blocked", RectF (tx, row.Y + S (c, 28.0f), tw, S (c, 17.0f)), 12.0f, kInk3);

			Dot (c, row.GetRight () - S (c, 14.0f), row.Y + row.Height / 2.0f, S (c, 8.0f), is_allowed ? kSteel : kCrimson);

			RectF hot = row;

			hot.Intersect (view);

			if (hot.Height > 1.0f)
				AddHot (hot, NW_HIT_DETAIL_ROW, (int)i);
		}

		c.g->ResetClip ();

		Scrollbar (c, view, content_h, scroll);

		// detail panel
		RectF main (column.GetRight () + S (c, 30.0f), area.Y - S (c, 2.0f), area.GetRight () - column.GetRight () - S (c, 30.0f) + S (c, 2.0f), area.Height + S (c, 2.0f));

		if (!snap->has_detail)
		{
			TextIn (c, L"Pick a program on the left.", RectF (main.X, main.Y, main.Width, S (c, 40.0f)), 14.0f, kInk2);
			return;
		}

		const DASH_APP_ROW &app = snap->detail;
		bool is_allowed = app.is_enabled != FALSE;
		float my = main.Y;

		// header
		{
			float ts = S (c, 56.0f);
			RectF tile (main.X, my, ts, ts);
			wchar_t initial[2] = {app.name[0] ? (wchar_t)towupper (app.name[0]) : L'?', 0};

			FillRound (c, tile, S (c, 14.0f), is_allowed ? kSteelTile : kCrimsonTint);
			TextIn (c, initial, tile, 22.0f, is_allowed ? kSteel : kCrimsonInk, kFontSemi, StringAlignmentCenter);

			// actions (right)
			float ax = main.GetRight ();

			ax -= Button (c, ax, my + S (c, 2.0f), S (c, 34.0f), L"Remove", BtnOutline, NW_HIT_ACTION, NW_ACT_REMOVE_APP, -1, true, 13.0f);
			ax -= S (c, 8.0f);
			ax -= Button (c, ax, my + S (c, 2.0f), S (c, 34.0f), L"Open folder", BtnSecondary, NW_HIT_ACTION, NW_ACT_OPEN_FOLDER, -1, true, 13.0f);
		ax -= S (c, 8.0f);
		ax -= Button (c, ax, my + S (c, 2.0f), S (c, 34.0f), L"Add rule", BtnSecondary, NW_HIT_ACTION, NW_ACT_APP_RULE, IcPlus, true, 13.0f);

			float tx = tile.GetRight () + S (c, 16.0f);
			float tw = ax - S (c, 12.0f) - tx;
			float nw = std::min (MeasureWidth (c, app.name, 24.0f, kFontSemi) + S (c, 4.0f), tw * 0.6f);

			TextIn (c, app.name, RectF (tx, my + S (c, 2.0f), nw, S (c, 32.0f)), 24.0f, kInk, kFontSemi);

			wchar_t badge[128];
			bool is_signed = snap->detail_signer[0] != 0;

			if (is_signed)
				swprintf_s (badge, L"Signed \x00B7 %s", snap->detail_signer);
			else
				swprintf_s (badge, L"Not signed");

			float bw = std::min (MeasureWidth (c, badge, 11.0f, kFontSemi) + S (c, 16.0f), tw - nw - S (c, 10.0f));
			float bx = tx + nw + S (c, 10.0f);

			if (bw > S (c, 40.0f))
			{
				RectF chip (bx, my + S (c, 9.0f), bw, S (c, 20.0f));

				FillRound (c, chip, S (c, 6.0f), is_signed ? kMintBg : kQuiet);
				TextIn (c, badge, RectF (chip.X + S (c, 8.0f), chip.Y, chip.Width - S (c, 12.0f), chip.Height), 11.0f, is_signed ? kMintInk : kInk2, kFontSemi);

				bx += bw + S (c, 8.0f);
			}

			if (app.is_system && bx + S (c, 60.0f) < main.GetRight ())
			{
				RectF chip (bx, my + S (c, 9.0f), MeasureWidth (c, L"System", 11.0f) + S (c, 14.0f), S (c, 20.0f));

				FillRound (c, chip, S (c, 6.0f), kSysChip);
				TextIn (c, L"System", chip, 11.0f, kInk2, kFont, StringAlignmentCenter);
			}

			TextIn (c, app.path[0] ? app.path : L"\x2014", RectF (tx, my + S (c, 36.0f), tw, S (c, 18.0f)), 12.0f, kInk3, kFontMono);

			my += ts + S (c, 16.0f);
		}

		// allow / block
		{
			RectF seg (main.X, my, main.Width, S (c, 46.0f));

			FillRound (c, seg, S (c, 11.0f), kField);
			StrokeRound (c, seg, S (c, 11.0f), kBorder);

			float half = (seg.Width - S (c, 12.0f)) / 2.0f;

			for (int i = 0; i < 2; i++)
			{
				RectF r (seg.X + S (c, 4.0f) + (half + S (c, 4.0f)) * (float)i, seg.Y + S (c, 4.0f), half, S (c, 38.0f));
				bool is_active = (i == 0) ? is_allowed : !is_allowed;
				bool is_hover = IsHover (c, NW_HIT_DETAIL_MODE, i);
				const wchar_t *label = (i == 0) ? L"Allow" : L"Block";
				Color ink = kInk2;
				Color dot = kInk3;

				if (is_active)
				{
					FillRound (c, r, S (c, 8.0f), (i == 0) ? kSteelTile : kCrimsonTint);
					StrokeRound (c, r, S (c, 8.0f), (i == 0) ? kSteelLine : kPanicLine);

					ink = (i == 0) ? kSteelInk : kCrimsonSoft;
					dot = (i == 0) ? kSteel : kCrimsonHot;
				}
				else if (is_hover)
				{
					FillRound (c, r, S (c, 8.0f), kQuiet);
					ink = kInk;
				}

				float lw = MeasureWidth (c, label, 13.0f, kFontSemi);
				float gx = r.X + (r.Width - (lw + S (c, 14.0f))) / 2.0f;

				Dot (c, gx + S (c, 3.5f), r.Y + r.Height / 2.0f, S (c, 7.0f), dot);
				TextIn (c, label, RectF (gx + S (c, 14.0f), r.Y, lw + S (c, 4.0f), r.Height), 13.0f, ink, kFontSemi);

				AddHot (r, NW_HIT_DETAIL_MODE, i);
			}

			my += S (c, 46.0f) + S (c, 16.0f);
		}

		// numbers
		{
			float gap = S (c, 12.0f);
			float sw = (main.Width - gap * 2.0f) / 3.0f;
			float sh = S (c, 80.0f);
			const wchar_t *labels[] = {L"Seen in the recent log", L"Blocked attempts", L"Hosts contacted"};
			ULONG values[] = {snap->detail_seen, snap->detail_blocked, snap->detail_host_total};

			for (int i = 0; i < 3; i++)
			{
				RectF card (main.X + (sw + gap) * (float)i, my, sw, sh);
				wchar_t number[24];

				Card (c, card);
				FormatNumber (values[i], number, _countof (number));

				TextIn (c, labels[i], RectF (card.X + S (c, 16.0f), card.Y + S (c, 14.0f), card.Width - S (c, 32.0f), S (c, 18.0f)), 13.0f, kInk2);
				TextIn (c, number, RectF (card.X + S (c, 16.0f), card.Y + S (c, 38.0f), card.Width - S (c, 32.0f), S (c, 28.0f)), 22.0f, (i == 1 && values[i]) ? kCrimsonSoft : kInk, kFontSemi);
			}

			my += sh + S (c, 12.0f);
		}

		// talks to
		RectF table (main.X, my, main.Width, main.GetBottom () - my);

		if (table.Height < S (c, 90.0f))
			return;

		Card (c, table);

		float px = S (c, 18.0f);
		float tx = table.X + px;
		float tw = table.Width - px * 2.0f;
		float ty = table.Y + S (c, 16.0f);

		TextIn (c, L"Talks to", RectF (tx, ty, tw, S (c, 18.0f)), 13.0f, kInk2);
		TextIn (c, L"From the recent connection log", RectF (tx, ty, tw, S (c, 18.0f)), 12.0f, kInk3, kFont, StringAlignmentFar);

		ty += S (c, 30.0f);

		float col_status = S (c, 80.0f);
		float col_count = S (c, 70.0f);
		float host_w = tw - col_status - col_count - S (c, 24.0f);

		TextIn (c, L"Host", RectF (tx, ty, host_w, S (c, 24.0f)), 12.0f, kInk3);
		TextIn (c, L"Count", RectF (tx + host_w + S (c, 12.0f), ty, col_count, S (c, 24.0f)), 12.0f, kInk3, kFont, StringAlignmentFar);
		TextIn (c, L"Status", RectF (tx + tw - col_status, ty, col_status, S (c, 24.0f)), 12.0f, kInk3, kFont, StringAlignmentFar);

		ty += S (c, 26.0f);

		if (!snap->detail_host_count)
		{
			HLine (c, tx, tx + tw, ty, kDivider);
			TextIn (c, L"No traffic from this program in the recent log.", RectF (tx, ty + S (c, 8.0f), tw, S (c, 30.0f)), 13.0f, kInk2);
			return;
		}

		float rh = S (c, 36.0f);

		for (ULONG i = 0; i < snap->detail_host_count; i++)
		{
			const DASH_NET_HOST &host = snap->detail_hosts[i];
			wchar_t number[24];

			if (ty + rh > table.GetBottom () - S (c, 8.0f))
				break;

			HLine (c, tx, tx + tw, ty, kDivider);

			FormatNumber (host.count, number, _countof (number));

			TextIn (c, host.remote, RectF (tx, ty, host_w, rh), 12.0f, kInkMono, kFontMono);
			TextIn (c, number, RectF (tx + host_w + S (c, 12.0f), ty, col_count, rh), 13.0f, kInk2, kFont, StringAlignmentFar);
			TextIn (c, host.is_blocked ? L"Blocked" : L"Allowed", RectF (tx + tw - col_status, ty, col_status, rh), 12.0f, host.is_blocked ? kCrimsonSoft : kSteelInk, kFontSemi, StringAlignmentFar);

			ty += rh;
		}
	}

	//
	// Settings page
	//

	// one settings row: title + description on the left, control on the right; returns row height
	float SettingRow (const Ctx &c, RectF row, const wchar_t *title, const wchar_t *description, bool is_first)
	{
		if (!is_first)
			HLine (c, row.X, row.GetRight (), row.Y, kDivider);

		float pad = S (c, 20.0f);

		TextIn (c, title, RectF (row.X + pad, row.Y + S (c, 16.0f), row.Width - pad * 2.0f - S (c, 180.0f), S (c, 20.0f)), 14.0f, kInk, kFontSemi);
		TextIn (c, description, RectF (row.X + pad, row.Y + S (c, 38.0f), row.Width - pad * 2.0f - S (c, 180.0f), S (c, 18.0f)), 13.0f, kInk2);

		return row.Height;
	}

	void SettingSwitch (const Ctx &c, RectF row, int setting, bool is_on)
	{
		float tx = row.GetRight () - S (c, 20.0f) - S (c, 44.0f);
		float ty = row.Y + (row.Height - S (c, 24.0f)) / 2.0f;
		bool is_hover = IsHover (c, NW_HIT_SETTING, setting);

		Toggle (c, tx, ty, is_on, 20 + setting, is_hover);

		AddHot (RectF (row.X, row.Y, row.Width, row.Height), NW_HIT_SETTING, setting);
	}

	void DrawSettings (const Ctx &c, const DASH_SNAPSHOT *snap, RectF area)
	{
		static const wchar_t *sections[] = {L"General", L"Notifications", L"Password lock", L"Blocklist"};

		TextIn (c, L"Settings", RectF (area.X + S (c, 12.0f), area.Y, S (c, 200.0f), S (c, 32.0f)), 28.0f, kInk, kFontSemi);

		float sy = area.Y + S (c, 48.0f);

		for (int i = 0; i < NW_SECTION_COUNT; i++)
		{
			RectF tab (area.X, sy, S (c, 200.0f), S (c, 38.0f));
			bool is_active = (c.ui->settings_section == i);
			bool is_hover = IsHover (c, NW_HIT_SECTION, i);

			if (is_active || is_hover)
				FillRound (c, tab, S (c, 8.0f), kHover);

			if (is_active)
			{
				SolidBrush bar (kCrimson);
				c.g->FillRectangle (&bar, tab.X, tab.Y + S (c, 8.0f), S (c, 2.0f), tab.Height - S (c, 16.0f));
			}

			TextIn (c, sections[i], RectF (tab.X + S (c, 12.0f), tab.Y, tab.Width - S (c, 24.0f), tab.Height), 14.0f, is_active || is_hover ? kInk : kInk2);

			AddHot (tab, NW_HIT_SECTION, i);

			sy += S (c, 40.0f);
		}

		float x = area.X + S (c, 228.0f);
		float w = std::min (area.GetRight () - x, S (c, 820.0f));
		float y = area.Y + S (c, 48.0f);
		float row_h = S (c, 74.0f);
		float btn_h = S (c, 38.0f);

		if (c.ui->settings_section == NW_SECTION_LOCK)
		{
			bool has_lock = snap->shields[NW_SHIELD_LOCK] != FALSE;
			RectF card (x, y, w, row_h * 3.0f + S (c, 10.0f));

			Card (c, card);

			// lock switch with icon
			{
				RectF row (x, y, w, row_h + S (c, 10.0f));
				float ts = S (c, 44.0f);
				RectF tile (x + S (c, 20.0f), row.Y + (row.Height - ts) / 2.0f, ts, ts);
				float tx = tile.GetRight () + S (c, 16.0f);

				FillRound (c, tile, S (c, 11.0f), kCrimsonTint);
				Icon (c, IcLock, tile.X + S (c, 11.0f), tile.Y + S (c, 11.0f), S (c, 22.0f), kCrimsonInk, 2.0f);

				TextIn (c, L"Password lock", RectF (tx, row.Y + S (c, 18.0f), w - (tx - x) - S (c, 90.0f), S (c, 22.0f)), 16.0f, kInk, kFontSemi);
				TextIn (c, L"Ask for a password before anyone lowers protection. Adds 10 points to the score.", RectF (tx, row.Y + S (c, 43.0f), w - (tx - x) - S (c, 90.0f), S (c, 18.0f)), 13.0f, kInk2);

				SettingSwitch (c, row, NW_SET_LOCK, has_lock);

				y += row.Height;
			}

			{
				RectF row (x, y, w, row_h);

				SettingRow (c, row, L"Password", has_lock ? L"Stored as PBKDF2-SHA256 with 120,000 rounds and a random salt" : L"No password yet. Setting one turns the lock on.", false);
				Button (c, row.GetRight () - S (c, 20.0f), row.Y + (row_h - btn_h) / 2.0f, btn_h, has_lock ? L"Change password" : L"Set password", BtnSecondary, NW_HIT_ACTION, NW_ACT_CHANGE_PASSWORD, -1, true);

				y += row_h;
			}

			{
				RectF row (x, y, w, row_h);

				SettingRow (c, row, L"Lock out after", L"Wrong passwords in a row before a 30 second pause", false);
				TextIn (c, L"5 attempts", RectF (row.X, row.Y, row.Width - S (c, 20.0f), row.Height), 14.0f, kInk2, kFont, StringAlignmentFar);

				y += row_h;
			}

			y = card.GetBottom () + S (c, 16.0f);

			// what is protected
			static const wchar_t *asks[] = {L"Turning a shield off", L"Allowing a blocked program", L"Lifting a panic lockdown", L"Turning filtering off", L"Turning a rule off", L"Removing a program"};

			RectF list (x, y, w, S (c, 18.0f + 22.0f + 14.0f) + S (c, 34.0f) * 3.0f + S (c, 6.0f));

			Card (c, list);

			TextIn (c, has_lock ? L"The password is asked before" : L"With the lock on, the password is asked before", RectF (x + S (c, 20.0f), y + S (c, 18.0f), w - S (c, 40.0f), S (c, 20.0f)), 14.0f, kInk, kFontSemi);

			float colw = (w - S (c, 40.0f) - S (c, 24.0f)) / 2.0f;

			for (int i = 0; i < (int)_countof (asks); i++)
			{
				float ix = x + S (c, 20.0f) + (colw + S (c, 24.0f)) * (float)(i % 2);
				float iy = y + S (c, 54.0f) + S (c, 34.0f) * (float)(i / 2);
				RectF box (ix, iy + S (c, 5.0f), S (c, 20.0f), S (c, 20.0f));

				if (has_lock)
				{
					FillRound (c, box, S (c, 5.0f), kCrimson);
					Icon (c, IcCheck, box.X + S (c, 3.0f), box.Y + S (c, 3.0f), S (c, 14.0f), kWhite, 2.6f);
				}
				else
				{
					StrokeRound (c, box, S (c, 5.0f), Color (255, 58, 52, 57), 2.0f);
				}

				TextIn (c, asks[i], RectF (ix + S (c, 32.0f), iy, colw - S (c, 32.0f), S (c, 30.0f)), 14.0f, has_lock ? kInk : kInk2);
			}
		}
		else if (c.ui->settings_section == NW_SECTION_NOTIFY)
		{
			struct Row
			{
				int setting;
				const wchar_t *title;
				const wchar_t *description;
				BOOL value;
			};

			const Row rows[] = {
				{NW_SET_NOTIFY, L"Ask about new programs", L"Show an alert the first time a program tries to go online", snap->set_notify},
				{NW_SET_SOUND, L"Play a sound", L"A short sound with every new alert", snap->set_sound},
				{NW_SET_SILENT, L"Stay quiet in full screen", L"No sound while a game or video fills the screen", snap->set_silent},
				{NW_SET_TRAY, L"Show next to the tray", L"Alerts open in the corner instead of the middle of the screen", snap->set_tray}
			};

			RectF card (x, y, w, row_h * (float)_countof (rows));

			Card (c, card);

			for (int i = 0; i < (int)_countof (rows); i++)
			{
				RectF row (x, y + row_h * (float)i, w, row_h);

				SettingRow (c, row, rows[i].title, rows[i].description, i == 0);
				SettingSwitch (c, row, rows[i].setting, rows[i].value != FALSE);
			}
		}
		else if (c.ui->settings_section == NW_SECTION_BLOCKLIST)
		{
			struct List
			{
				const wchar_t *title;
				const wchar_t *description;
			};

			static const List lists[] = {
				{L"Tracking and telemetry", L"Servers that collect usage data from Windows and common programs"},
				{L"Windows Update servers", L"Addresses used to download updates and drivers"},
				{L"Extra lists", L"Ads, analytics and other services some people want gone"}
			};

			static const wchar_t *states[] = {L"Off", L"Allow", L"Block"};

			TextIn (c, L"Built-in address lists. Choose to leave each one alone, always allow it, or block it everywhere.", RectF (x, y, w, S (c, 20.0f)), 13.0f, kInk2);

			y += S (c, 32.0f);

			RectF card (x, y, w, row_h * (float)_countof (lists));

			Card (c, card);

			for (int i = 0; i < (int)_countof (lists); i++)
			{
				RectF row (x, y + row_h * (float)i, w, row_h);

				SettingRow (c, row, lists[i].title, lists[i].description, i == 0);

				// segmented control (right)
				float seg_w = S (c, 66.0f);
				float seg_h = S (c, 32.0f);
				float sx = row.GetRight () - S (c, 20.0f) - seg_w * 3.0f - S (c, 8.0f);
				float sy2 = row.Y + (row.Height - seg_h) / 2.0f;
				RectF seg (sx, sy2, seg_w * 3.0f + S (c, 8.0f), seg_h);

				FillRound (c, seg, S (c, 9.0f), kSeg);
				StrokeRound (c, seg, S (c, 9.0f), kBorder, 1.0f);

				for (int s = 0; s < 3; s++)
				{
					RectF cell (sx + S (c, 4.0f) + seg_w * (float)s, sy2 + S (c, 4.0f), seg_w, seg_h - S (c, 8.0f));
					int idx = i * 3 + s;
					bool is_on = (snap->blocklist[i] == s);
					bool is_hover = IsHover (c, NW_HIT_BLOCKLIST, idx);
					Color fg = kInk2;

					if (is_on)
					{
						Color bg = (s == 2) ? kCrimson : (s == 1 ? Color (255, 43, 61, 80) : kRaised);

						FillRound (c, cell, S (c, 6.0f), bg);
						fg = (s == 1) ? Color (255, 227, 238, 249) : kWhite;
					}
					else if (is_hover)
					{
						FillRound (c, cell, S (c, 6.0f), kHover);
						fg = kInk;
					}

					TextIn (c, states[s], cell, 13.0f, fg, is_on ? kFontSemi : kFont, StringAlignmentCenter);

					AddHot (cell, NW_HIT_BLOCKLIST, idx);
				}
			}
		}
		else
		{
			struct Row
			{
				int setting;
				const wchar_t *title;
				const wchar_t *description;
				BOOL value;
			};

			const Row rows[] = {
				{NW_SET_AUTORUN, L"Start with Windows", L"Open NapWall in the tray when you sign in", snap->set_autorun},
				{NW_SET_STARTMIN, L"Start minimized", L"Stay in the tray instead of opening this window", snap->set_startmin},
				{NW_SET_LOG, L"Keep a log", L"Write every blocked connection to a log file", snap->set_log}
			};

			RectF card (x, y, w, row_h * (float)(_countof (rows) + 1));

			Card (c, card);

			{
				RectF row (x, y, w, row_h);

				SettingRow (c, row, L"Protection level", L"Run the first-time setup again: Relaxed, Balanced or Fortress", true);
				Button (c, row.GetRight () - S (c, 20.0f), row.Y + (row_h - btn_h) / 2.0f, btn_h, L"Run setup", BtnSecondary, NW_HIT_ACTION, NW_ACT_RUN_SETUP, -1, true);
			}

			for (int i = 0; i < (int)_countof (rows); i++)
			{
				RectF row (x, y + row_h * (float)(i + 1), w, row_h);

				SettingRow (c, row, rows[i].title, rows[i].description, false);
				SettingSwitch (c, row, rows[i].setting, rows[i].value != FALSE);
			}

			y = card.GetBottom () + S (c, 16.0f);

			// keyboard
			static const wchar_t *keys[][2] = {{L"Ctrl K", L"Command palette"}, {L"Ctrl 1\x2013" L"8", L"Switch pages"}, {L"Ctrl F", L"Search applications"}, {L"Ctrl Alt Shift P", L"Panic lockdown, works anywhere"}};

			RectF kcard (x, y, w, S (c, 18.0f + 22.0f + 12.0f) + S (c, 32.0f) * (float)_countof (keys) + S (c, 6.0f));

			Card (c, kcard);

			TextIn (c, L"Keyboard", RectF (x + S (c, 20.0f), y + S (c, 18.0f), w - S (c, 40.0f), S (c, 20.0f)), 14.0f, kInk, kFontSemi);

			for (int i = 0; i < (int)_countof (keys); i++)
			{
				float ky = y + S (c, 52.0f) + S (c, 32.0f) * (float)i;
				float kw = Kbd (c, keys[i][0], x + S (c, 20.0f), ky + S (c, 14.0f));

				TextIn (c, keys[i][1], RectF (x + S (c, 20.0f) + std::max (kw, S (c, 130.0f)) + S (c, 14.0f), ky, w - S (c, 200.0f), S (c, 28.0f)), 13.0f, kInk2);
			}
		}
	}

	//
	// Command palette (overlay)
	//

	void DrawPalette (const Ctx &c, const DASH_SNAPSHOT *snap, float w, float h)
	{
		static const wchar_t *groups[] = {L"Applications", L"Shields", L"Go to"};

		{
			SolidBrush shade (Color (184, 5, 4, 7));
			c.g->FillRectangle (&shade, 0.0f, 0.0f, w, h);

			AddHot (RectF (0.0f, 0.0f, w, h), NW_HIT_PALETTE_SHADE);
		}

		// size from the content
		float query_h = S (c, 64.0f);
		float group_h = S (c, 32.0f);
		float item_h = S (c, 48.0f);
		float foot_h = S (c, 44.0f);
		float list_h = 0.0f;
		int last_group = -1;

		for (ULONG i = 0; i < snap->palette_count; i++)
		{
			if (snap->palette[i].group != last_group)
			{
				list_h += group_h;
				last_group = snap->palette[i].group;
			}

			list_h += item_h;
		}

		if (!snap->palette_count)
			list_h = S (c, 72.0f);

		float bw = std::min (S (c, 640.0f), w - S (c, 48.0f));
		float bh = query_h + list_h + S (c, 8.0f) + foot_h;
		RectF box ((w - bw) / 2.0f, std::max (S (c, 90.0f), h * 0.15f), bw, bh);

		FillRound (c, box, S (c, 16.0f), Color (255, 21, 19, 23));
		StrokeRound (c, box, S (c, 16.0f), kBorderHi);

		AddHot (box, NW_HIT_PALETTE_BOX);

		// query
		{
			float y = box.Y;

			Icon (c, IcSearch, box.X + S (c, 20.0f), y + (query_h - S (c, 20.0f)) / 2.0f, S (c, 20.0f), kCrimsonInk, 2.2f);

			float qx = box.X + S (c, 54.0f);
			float kw = MeasureWidth (c, L"Esc", 11.0f, kFontMono) + S (c, 14.0f);
			RectF qbox (qx, y, box.Width - S (c, 54.0f) - kw - S (c, 32.0f), query_h);

			if (c.ui->palette_query[0])
				TextIn (c, c.ui->palette_query, qbox, 19.0f, kInk);
			else
				TextIn (c, L"Type a command or a program name", qbox, 19.0f, kInk3);

			if (std::fmod (c.pulse, 1.0f) < 0.55f)
			{
				float caret_x = qx + (c.ui->palette_query[0] ? MeasureWidth (c, c.ui->palette_query, 19.0f) + S (c, 1.0f) : 0.0f);

				caret_x = std::min (caret_x, qbox.GetRight ());

				SolidBrush caret (kCrimsonHot);
				c.g->FillRectangle (&caret, caret_x, y + (query_h - S (c, 22.0f)) / 2.0f, S (c, 2.0f), S (c, 22.0f));
			}

			Kbd (c, L"Esc", box.GetRight () - S (c, 20.0f) - kw, y + query_h / 2.0f);

			HLine (c, box.X, box.GetRight (), y + query_h - S (c, 1.0f), kBorder);
		}

		// results
		float y = box.Y + query_h;

		if (!snap->palette_count)
		{
			wchar_t empty[128];

			swprintf_s (empty, L"Nothing matches \x201C%s\x201D", c.ui->palette_query);
			TextIn (c, empty, RectF (box.X + S (c, 20.0f), y, box.Width - S (c, 40.0f), list_h), 14.0f, kInk2, kFont, StringAlignmentCenter);

			y += list_h;
		}

		last_group = -1;

		for (ULONG i = 0; i < snap->palette_count; i++)
		{
			const DASH_PALETTE_ITEM &item = snap->palette[i];

			if (item.group != last_group)
			{
				last_group = item.group;

				TextIn (c, groups[std::clamp (item.group, 0, 2)], RectF (box.X + S (c, 18.0f), y + S (c, 10.0f), box.Width - S (c, 36.0f), S (c, 18.0f)), 12.0f, kInk3, kFontSemi);

				y += group_h;
			}

			RectF row (box.X, y, box.Width, item_h);
			bool is_sel = ((INT)i == c.ui->palette_sel);

			if (is_sel)
			{
				SolidBrush fill (Color (255, 36, 22, 26));
				c.g->FillRectangle (&fill, row);

				SolidBrush bar (kCrimson);
				c.g->FillRectangle (&bar, row.X, row.Y, S (c, 3.0f), row.Height);
			}

			// icon tile
			float ts = S (c, 30.0f);
			RectF tile (row.X + S (c, 18.0f), row.Y + (item_h - ts) / 2.0f, ts, ts);
			int icon = IcArrowRight;
			Color tile_bg = kQuiet;
			Color tile_fg = kInk2;

			switch (item.icon)
			{
				case NW_PAL_ICON_BLOCK:
					icon = IcBan;
					tile_bg = kCrimsonTint;
					tile_fg = kCrimsonInk;
					break;

				case NW_PAL_ICON_ALLOW:
					icon = IcCheck;
					tile_bg = kSteelTile;
					tile_fg = kSteel;
					break;

				case NW_PAL_ICON_SHIELD:
					icon = IcShield;
					break;

				case NW_PAL_ICON_PANIC:
					icon = IcLock;
					tile_bg = kCrimsonTint;
					tile_fg = kCrimsonInk;
					break;
			}

			FillRound (c, tile, S (c, 8.0f), tile_bg);
			Icon (c, icon, tile.X + S (c, 7.0f), tile.Y + S (c, 7.0f), S (c, 16.0f), tile_fg, 2.2f);

			// right side: hint and the enter key on the selected row
			float right = row.GetRight () - S (c, 18.0f);

			if (is_sel)
			{
				float kw = MeasureWidth (c, L"Enter", 11.0f, kFontMono) + S (c, 14.0f);

				Kbd (c, L"Enter", right - kw, row.Y + item_h / 2.0f);
				right -= kw + S (c, 12.0f);
			}

			float hw = MeasureWidth (c, item.hint, 12.0f) + S (c, 4.0f);
			bool is_state = (item.group == NW_PAL_GROUP_SHIELDS && item.icon == NW_PAL_ICON_SHIELD);

			TextIn (c, item.hint, RectF (right - hw, row.Y, hw, item_h), 12.0f, (is_state && item.is_on) ? kMintInk : kInk3, kFont, StringAlignmentFar);

			// title with the matched part highlighted
			float tx = tile.GetRight () + S (c, 14.0f);
			float tmax = right - hw - S (c, 16.0f);
			const wchar_t *title = item.title;
			int start = item.match_start;
			int length = item.match_length;
			int total = (int)wcslen (title);
			Color base = is_sel ? kInk : kInkMono;

			if (start < 0 || start + length > total)
			{
				TextIn (c, title, RectF (tx, row.Y, tmax - tx, item_h), 14.0f, base);
			}
			else
			{
				wchar_t part[112];
				float px = tx;

				wcsncpy_s (part, title, (size_t)start);

				if (part[0])
				{
					float pw = MeasureWidth (c, part, 14.0f);

					TextIn (c, part, RectF (px, row.Y, std::max (tmax - px, 1.0f), item_h), 14.0f, base);
					px += pw;
				}

				wcsncpy_s (part, title + start, (size_t)length);

				{
					float pw = MeasureWidth (c, part, 14.0f, kFontSemi);

					TextIn (c, part, RectF (px, row.Y, std::max (tmax - px, 1.0f), item_h), 14.0f, kCrimsonSoft, kFontSemi);
					px += pw;
				}

				if (title[start + length] && px < tmax)
					TextIn (c, title + start + length, RectF (px, row.Y, tmax - px, item_h), 14.0f, base);
			}

			AddHot (row, NW_HIT_PALETTE_ITEM, (int)i);

			y += item_h;
		}

		// footer
		float fy = box.GetBottom () - foot_h;

		HLine (c, box.X, box.GetRight (), fy, kBorder);

		{
			float fx = box.X + S (c, 20.0f);
			float cy = fy + foot_h / 2.0f;

			fx += Kbd (c, L"\x2191", fx, cy) + S (c, 6.0f);
			fx += Kbd (c, L"\x2193", fx, cy) + S (c, 6.0f);
			TextIn (c, L"Move", RectF (fx, fy, S (c, 40.0f), foot_h), 12.0f, kInk3);
			fx += MeasureWidth (c, L"Move", 12.0f) + S (c, 18.0f);

			fx += Kbd (c, L"Enter", fx, cy) + S (c, 6.0f);
			TextIn (c, L"Run", RectF (fx, fy, S (c, 30.0f), foot_h), 12.0f, kInk3);
			fx += MeasureWidth (c, L"Run", 12.0f) + S (c, 18.0f);

			fx += Kbd (c, L"Esc", fx, cy) + S (c, 6.0f);
			TextIn (c, L"Close", RectF (fx, fy, S (c, 40.0f), foot_h), 12.0f, kInk3);

			float kw = MeasureWidth (c, L"Ctrl K", 11.0f, kFontMono) + S (c, 14.0f);
			float rx = box.GetRight () - S (c, 20.0f) - kw;

			Kbd (c, L"Ctrl K", rx, cy);

			float lw = MeasureWidth (c, L"Open anywhere with", 12.0f) + S (c, 4.0f);

			if (rx - S (c, 8.0f) - lw > fx + S (c, 60.0f))
				TextIn (c, L"Open anywhere with", RectF (rx - S (c, 8.0f) - lw, fy, lw, foot_h), 12.0f, kInk3);
		}
	}

	//
	// First run (full window)
	//

	void DrawOnboarding (const Ctx &c, const DASH_SNAPSHOT *snap, float w, float h)
	{
		struct Level
		{
			const wchar_t *name;
			const wchar_t *description;
			const wchar_t *point1;
			const wchar_t *point2;
			int icon;
		};

		static const Level levels[] = {
			{L"Relaxed", L"The essentials with fewer prompts. Good for a home PC you know well.", L"Firewall engine, stealth and worm shield", L"Score 60 \x00B7 Guarded", IcPlus},
			{L"Balanced", L"Strong protection that stays out of your way. The right choice for most people.", L"Adds boot guard and telemetry blocker", L"Score 80 \x00B7 Hardened", IcShield},
			{L"Fortress", L"Every shield on, and a password before anything is lowered. For shared or sensitive PCs.", L"Adds DNS guard and password lock", L"Score 100 \x00B7 Fortress", IcLock}
		};

		float th = S (c, kTitleH);

		// faint crimson light in the corner
		{
			float r = S (c, 360.0f);
			GraphicsPath path;

			path.AddEllipse (w - S (c, 100.0f) - r, -S (c, 40.0f) - r, r * 2.0f, r * 2.0f);

			PathGradientBrush glow (&path);
			Color edge (0, 229, 41, 59);
			INT count = 1;

			glow.SetCenterColor (Color (34, 229, 41, 59));
			glow.SetSurroundColors (&edge, &count);

			c.g->FillPath (&glow, &path);
		}

		// title bar
		AddHot (RectF (0.0f, 0.0f, w, th), NW_HIT_CAPTION);

		DrawLogo (c, S (c, 20.0f), (th - S (c, 20.0f)) / 2.0f, S (c, 20.0f));
		TextIn (c, L"NapWall setup", RectF (S (c, 52.0f), 0.0f, S (c, 200.0f), th), 14.0f, kInk, kFontSemi);

		{
			RectF close (w - S (c, 46.0f), 0.0f, S (c, 46.0f), th);
			bool is_hover = IsHover (c, NW_HIT_CLOSE);

			if (is_hover)
			{
				SolidBrush fill (kCloseHover);
				c.g->FillRectangle (&fill, close);
			}

			Pen pen (is_hover ? kWhite : kInk2, S (c, 1.0f));
			float cx = std::floor (close.X + close.Width / 2.0f) + 0.5f;
			float cy = std::floor (th / 2.0f) + 0.5f;
			float d = S (c, 5.0f);

			c.g->DrawLine (&pen, cx - d, cy - d, cx + d, cy + d);
			c.g->DrawLine (&pen, cx + d, cy - d, cx - d, cy + d);

			AddHot (close, NW_HIT_CLOSE);
		}

		float px = Clampf (w * 0.07f, S (c, 32.0f), S (c, 88.0f));
		float x = px;
		float cw = w - px * 2.0f;
		float y = th + S (c, 36.0f);

		TextIn (c, L"First-time setup", RectF (x, y, cw, S (c, 18.0f)), 13.0f, kInk3);
		y += S (c, 30.0f);

		TextIn (c, L"How strict should NapWall be?", RectF (x, y, cw, S (c, 52.0f)), 44.0f, kInk, kFontSemi);
		y += S (c, 58.0f);

		{
			wchar_t text[200];
			wchar_t count[24];

			FormatNumber (snap->apps_total, count, _countof (count));
			swprintf_s (text, L"Applies right away, and you can change it any time from Shields. NapWall knows %s programs on this PC.", count);

			TextBox (c, text, RectF (x, y, std::min (cw, S (c, 680.0f)), S (c, 52.0f)), 17.0f, kInk2);
		}

		y += S (c, 64.0f);

		// options
		float foot_h = S (c, 46.0f);
		float gap = S (c, 20.0f);
		float ow = (cw - gap * 2.0f) / 3.0f;
		float oh = Clampf (h - y - S (c, 48.0f) - foot_h - S (c, 30.0f), S (c, 220.0f), S (c, 300.0f));

		for (int i = 0; i < 3; i++)
		{
			const Level &lv = levels[i];
			RectF card (x + (ow + gap) * (float)i, y, ow, oh);
			bool is_sel = (c.ui->onboard_level == i);
			bool is_hover = IsHover (c, NW_HIT_LEVEL, i);
			float radius = S (c, 16.0f);
			float pad = S (c, 26.0f);

			FillRound (c, card, radius, is_sel ? Color (255, 26, 16, 19) : kSurface);
			StrokeRound (c, card, radius, is_sel ? kCrimson : (is_hover ? Color (255, 58, 52, 57) : Color (255, 38, 34, 41)), is_sel ? 2.0f : 1.0f);

			// tile + radio
			float ts = S (c, 48.0f);
			RectF tile (card.X + pad, card.Y + pad, ts, ts);
			Color tile_bg = (i == 0) ? kSteelTile : ((i == 1) ? kCrimson : kCrimsonTint);
			Color tile_fg = (i == 0) ? kSteel : ((i == 1) ? kWhite : kCrimsonInk);

			FillRound (c, tile, S (c, 12.0f), tile_bg);
			Icon (c, lv.icon, tile.X + S (c, 12.0f), tile.Y + S (c, 12.0f), S (c, 24.0f), tile_fg, 2.0f);

			float rd = S (c, 22.0f);
			RectF radio (card.GetRight () - pad - rd, tile.Y + (ts - rd) / 2.0f, rd, rd);

			if (is_sel)
			{
				Dot (c, radio.X + rd / 2.0f, radio.Y + rd / 2.0f, rd, kCrimson);
				Icon (c, IcCheck, radio.X + S (c, 4.0f), radio.Y + S (c, 4.0f), S (c, 14.0f), kWhite, 2.8f);
			}
			else
			{
				Pen ring (Color (255, 58, 52, 57), S (c, 2.0f));
				c.g->DrawEllipse (&ring, radio.X + S (c, 1.0f), radio.Y + S (c, 1.0f), rd - S (c, 2.0f), rd - S (c, 2.0f));
			}

			float ty = tile.GetBottom () + S (c, 16.0f);
			float tw = card.Width - pad * 2.0f;
			float nw = MeasureWidth (c, lv.name, 20.0f, kFontSemi) + S (c, 4.0f);

			TextIn (c, lv.name, RectF (card.X + pad, ty, nw, S (c, 28.0f)), 20.0f, kInk, kFontSemi);

			if (i == 1)
			{
				float rw = MeasureWidth (c, L"Recommended", 11.0f, kFontSemi) + S (c, 16.0f);
				RectF chip (card.X + pad + nw + S (c, 10.0f), ty + S (c, 5.0f), rw, S (c, 19.0f));

				if (chip.GetRight () < card.GetRight () - pad)
				{
					FillRound (c, chip, S (c, 6.0f), kCrimson);
					TextIn (c, L"Recommended", chip, 11.0f, kWhite, kFontSemi, StringAlignmentCenter);
				}
			}

			ty += S (c, 36.0f);

			float bullets_h = S (c, 26.0f) * 2.0f;
			float desc_h = card.GetBottom () - pad - bullets_h - S (c, 8.0f) - ty;

			TextBox (c, lv.description, RectF (card.X + pad, ty, tw, desc_h), 13.0f, is_sel ? Color (255, 201, 195, 203) : kInk2);

			float by = card.GetBottom () - pad - bullets_h;
			Color bullet = (i == 0) ? kSteel : kCrimsonInk;
			const wchar_t *points[] = {lv.point1, lv.point2};

			for (int k = 0; k < 2; k++)
			{
				Dot (c, card.X + pad + S (c, 4.0f), by + S (c, 13.0f), S (c, 7.0f), bullet);
				TextIn (c, points[k], RectF (card.X + pad + S (c, 18.0f), by, tw - S (c, 18.0f), S (c, 26.0f)), 13.0f, Color (255, 201, 195, 203));

				by += S (c, 26.0f);
			}

			AddHot (card, NW_HIT_LEVEL, i);
		}

		// footer
		float fy = std::min (y + oh + S (c, 30.0f), h - S (c, 48.0f) - foot_h);

		Icon (c, IcInfo, x, fy + (foot_h - S (c, 16.0f)) / 2.0f, S (c, 16.0f), kInk3, 2.0f);
		TextIn (c, L"Only shields change. Your allow and block choices stay as they are.", RectF (x + S (c, 24.0f), fy, cw * 0.55f, foot_h), 13.0f, kInk3);

		float bx = x + cw;

		bx -= Button (c, bx, fy, foot_h, L"Continue", BtnPrimary, NW_HIT_ACTION, NW_ACT_ONBOARD_CONTINUE, IcArrowRight, true, 14.0f);
		bx -= S (c, 12.0f);
		Button (c, bx, fy, foot_h, L"Skip", BtnOutline, NW_HIT_ACTION, NW_ACT_ONBOARD_SKIP, -1, true, 14.0f);
	}

	//
	// Toast
	//

	void DrawToast (const Ctx &c, float w, float h)
	{
		float alpha = Clampf (c.ui->toast_alpha, 0.0f, 1.0f);

		if (alpha <= 0.01f || !c.ui->toast[0])
			return;

		float tw = MeasureWidth (c, c.ui->toast, 13.0f) + S (c, 52.0f);
		float th = S (c, 44.0f);
		float content_x = S (c, kSideW);
		float x = content_x + (w - content_x - tw) / 2.0f;
		float y = h - S (c, 28.0f) - th + (1.0f - alpha) * S (c, 12.0f);
		RectF r (x, y, tw, th);
		int a = (int)(255.0f * alpha);

		FillRound (c, r, S (c, 10.0f), WithAlpha (Color (255, 28, 26, 31), a));
		StrokeRound (c, r, S (c, 10.0f), WithAlpha (Color (255, 52, 48, 58), a));

		Dot (c, r.X + S (c, 20.0f), r.Y + th / 2.0f, S (c, 7.0f), WithAlpha (kCrimsonHot, a));

		TextIn (c, c.ui->toast, RectF (r.X + S (c, 34.0f), r.Y, tw - S (c, 46.0f), th), 13.0f, WithAlpha (kInk, a));
	}
}

extern "C" BOOL NwDash_Startup (VOID)
{
	GdiplusStartupInput input;

	if (g_token)
		return TRUE;

	return GdiplusStartup (&g_token, &input, NULL) == Ok;
}

extern "C" VOID NwDash_Shutdown (VOID)
{
	if (g_token)
	{
		ClearFonts ();

		GdiplusShutdown (g_token);
		g_token = 0;
	}
}

extern "C" INT NwDash_HitTest (
	_In_ INT x,
	_In_ INT y,
	_Out_ PINT out_index
)
{
	PointF pt ((float)x, (float)y);

	*out_index = -1;

	// last recorded region is on top
	for (int i = g_hot_count - 1; i >= 0; i--)
	{
		if (g_hot[i].r.Contains (pt))
		{
			*out_index = g_hot[i].index;
			return g_hot[i].kind;
		}
	}

	return NW_HIT_NONE;
}

extern "C" FLOAT NwDash_GetScrollMax (
	_In_ INT page
)
{
	if (page < 0 || page >= NW_PAGE_COUNT)
		return 0.0f;

	return g_scroll_max[page];
}

extern "C" VOID NwDash_Render (
	_In_ HDC hdc,
	_In_ INT width,
	_In_ INT height,
	_In_ UINT dpi,
	_In_ const DASH_SNAPSHOT *snap,
	_In_ const DASH_UI *ui,
	_In_ FLOAT anim,
	_In_ FLOAT pulse
)
{
	if (!g_token || !snap || !ui || width <= 0 || height <= 0)
		return;

	Graphics graphics (hdc);

	graphics.SetSmoothingMode (SmoothingModeAntiAlias);
	graphics.SetPixelOffsetMode (PixelOffsetModeHighQuality);
	graphics.SetTextRenderingHint (TextRenderingHintAntiAliasGridFit);
	graphics.SetCompositingQuality (CompositingQualityHighQuality);

	Ctx c;

	c.g = &graphics;
	c.s = (dpi ? (float)dpi : 96.0f) / 96.0f;
	c.anim = Clampf (anim, 0.0f, 1.0f);
	c.pulse = pulse;
	c.ui = ui;

	g_hot_count = 0;

	float w = (float)width;
	float h = (float)height;

	{
		SolidBrush ground (kGround);
		graphics.FillRectangle (&ground, 0.0f, 0.0f, w, h);
	}

	if (ui->is_onboarding)
	{
		DrawOnboarding (c, snap, w, h);
		DrawToast (c, w, h);

		return;
	}

	// content (slides in on page change)
	{
		float left = S (c, kSideW);
		float top = S (c, kTitleH);
		RectF area (left + S (c, kPadX), top + S (c, kPadY), w - left - S (c, kPadX) * 2.0f, h - top - S (c, kPadY) * 2.0f);
		float offset = (1.0f - Clampf (ui->page_anim, 0.0f, 1.0f)) * S (c, 16.0f);

		GraphicsState state = graphics.Save ();

		graphics.SetClip (RectF (left, top, w - left, h - top));
		graphics.TranslateTransform (0.0f, offset);

		switch (ui->page)
		{
			case NW_PAGE_SHIELDS:
				DrawShields (c, snap, area);
				break;

			case NW_PAGE_APPS:
				DrawApps (c, snap, area);
				break;

			case NW_PAGE_TRAFFIC:
				DrawTraffic (c, snap, area);
				break;

			case NW_PAGE_NETWORK:
				DrawNetwork (c, snap, area);
				break;

			case NW_PAGE_SETTINGS:
				DrawSettings (c, snap, area);
				break;

			case NW_PAGE_APPDETAIL:
				DrawAppDetail (c, snap, area);
				break;

			case NW_PAGE_RULES:
				DrawRules (c, snap, area);
				break;

			case NW_PAGE_CONNECTIONS:
				DrawConnections (c, snap, area);
				break;

			case NW_PAGE_RULEEDIT:
				DrawRuleEdit (c, snap, area);
				break;

			default:
				DrawOverview (c, snap, area);
				break;
		}

		graphics.Restore (state);
	}

	DrawSidebar (c, snap, h);
	DrawTitleBar (c, snap, w);

	if (ui->is_palette)
		DrawPalette (c, snap, w, h);

	DrawToast (c, w, h);
}

//
// Alert (new program) window
//

namespace
{
	struct AlertHot
	{
		RectF r;
		int part;
	};

	AlertHot g_ahot[16];
	int g_ahot_count = 0;
	RectF g_atile;

	void AlertAdd (const RectF &r, int part)
	{
		if (g_ahot_count < (int)_countof (g_ahot))
		{
			g_ahot[g_ahot_count].r = r;
			g_ahot[g_ahot_count].part = part;
			g_ahot_count += 1;
		}
	}

	Color Dim (const Color &col, bool is_on)
	{
		return is_on ? col : WithAlpha (col, 107);
	}

	void AlertButton (const Ctx &c, const NW_ALERT_VIEW *v, RectF r, const wchar_t *label, int part, int style, bool has_caret)
	{
		bool is_on = v->is_ready != FALSE;
		bool is_hover = is_on && v->hover == part;
		bool is_press = is_hover && v->press == part;
		float radius = S (c, 9.0f);
		Color bg, line, fg;

		if (style == BtnSteel)
		{
			bg = is_press ? Color (255, 36, 52, 68) : (is_hover ? Color (255, 52, 72, 94) : Color (255, 43, 61, 80));
			line = bg;
			fg = Color (255, 227, 238, 249);
		}
		else if (style == BtnPrimary)
		{
			bg = is_press ? Color (255, 196, 30, 46) : (is_hover ? kCrimsonHot : kCrimson);
			line = bg;
			fg = kWhite;
		}
		else
		{
			bg = is_press ? Color (255, 24, 22, 27) : (is_hover ? Color (255, 38, 35, 42) : Color (255, 28, 26, 31));
			line = is_hover ? Color (255, 74, 68, 82) : Color (255, 52, 48, 58);
			fg = kInk;
		}

		FillRound (c, r, radius, Dim (bg, is_on));
		StrokeRound (c, r, radius, Dim (line, is_on), 1.0f);

		if (has_caret)
		{
			float tw = MeasureWidth (c, label, 13.0f, kFontSemi);
			float cw = S (c, 8.0f);
			float total = tw + S (c, 8.0f) + cw;
			float x = r.X + (r.Width - total) / 2.0f;

			TextIn (c, label, RectF (x, r.Y, tw + S (c, 4.0f), r.Height), 13.0f, Dim (fg, is_on), kFontSemi);

			Pen pen (Dim (fg, is_on), S (c, 1.6f));
			pen.SetStartCap (LineCapRound);
			pen.SetEndCap (LineCapRound);

			float cx = x + tw + S (c, 8.0f);
			float cy = r.Y + r.Height / 2.0f - S (c, 2.0f);

			c.g->DrawLine (&pen, PointF (cx, cy), PointF (cx + cw / 2.0f, cy + S (c, 4.0f)));
			c.g->DrawLine (&pen, PointF (cx + cw / 2.0f, cy + S (c, 4.0f)), PointF (cx + cw, cy));
		}
		else
		{
			TextIn (c, label, r, 13.0f, Dim (fg, is_on), kFontSemi, StringAlignmentCenter);
		}

		AlertAdd (r, part);
	}

	float AlertLink (const Ctx &c, const NW_ALERT_VIEW *v, float x, float y, float h, const wchar_t *label, int icon, int part, bool is_right, bool is_enabled)
	{
		bool is_on = is_enabled && v->is_ready;
		bool is_hover = is_on && v->hover == part;
		float tw = MeasureWidth (c, label, 12.0f, kFontSemi);
		float isz = S (c, 14.0f);
		float w = S (c, 10.0f) + (icon >= 0 ? isz + S (c, 6.0f) : 0.0f) + tw + S (c, 10.0f);

		if (is_right)
			x -= w;

		RectF r (x, y, w, h);

		if (is_hover)
			FillRound (c, r, S (c, 7.0f), Color (255, 36, 33, 40));

		Color fg = is_on ? (is_hover ? kInk : kInk2) : kInk3;
		float tx = r.X + S (c, 10.0f);

		if (icon >= 0)
		{
			Icon (c, icon, tx, r.Y + (h - isz) / 2.0f, isz, fg, 1.9f);
			tx += isz + S (c, 6.0f);
		}

		TextIn (c, label, RectF (tx, r.Y, tw + S (c, 4.0f), h), 12.0f, fg, kFontSemi);

		if (is_on)
			AlertAdd (r, part);

		return w;
	}
}

extern "C" VOID NwAlert_Render (
	_In_ HDC hdc,
	_In_ INT width,
	_In_ INT height,
	_In_ UINT dpi,
	_In_ const NW_ALERT_VIEW *v
)
{
	static DASH_UI ui_dummy = {0};

	if (!v || width <= 0 || height <= 0)
		return;

	if (!g_token && !NwDash_Startup ())
		return;

	Graphics graphics (hdc);

	graphics.SetSmoothingMode (SmoothingModeAntiAlias);
	graphics.SetPixelOffsetMode (PixelOffsetModeHighQuality);
	graphics.SetTextRenderingHint (TextRenderingHintAntiAliasGridFit);
	graphics.SetCompositingQuality (CompositingQualityHighQuality);

	Ctx c;

	c.g = &graphics;
	c.s = (dpi ? (float)dpi : 96.0f) / 96.0f;
	c.anim = 1.0f;
	c.pulse = 0.0f;
	c.ui = &ui_dummy;

	ui_dummy.hover_kind = NW_HIT_NONE;

	g_ahot_count = 0;

	float w = (float)width;
	float h = (float)height;
	float pad = S (c, 16.0f);

	// frame
	{
		SolidBrush bg (Color (255, 20, 18, 22));
		graphics.FillRectangle (&bg, 0.0f, 0.0f, w, h);

		Pen line (Color (255, 52, 46, 54), 1.0f);
		graphics.DrawRectangle (&line, 0.0f, 0.0f, w - 1.0f, h - 1.0f);

		SolidBrush strip (v->is_panic ? kCrimsonHot : kCrimson);
		graphics.FillRectangle (&strip, 0.0f, 0.0f, w, S (c, 2.0f));
	}

	// header
	float head_h = S (c, 40.0f);

	DrawLogo (c, pad, S (c, 12.0f), S (c, 17.0f));
	TextIn (c, L"NapWall", RectF (pad + S (c, 24.0f), S (c, 2.0f), S (c, 120.0f), head_h), 12.0f, kInk2, kFontSemi);

	{
		RectF close (w - S (c, 8.0f) - S (c, 28.0f), S (c, 8.0f), S (c, 28.0f), S (c, 28.0f));
		bool is_hover = v->hover == NW_AHIT_CLOSE;

		if (is_hover)
			FillRound (c, close, S (c, 7.0f), kCloseHover);

		Pen pen (is_hover ? kWhite : kInk2, S (c, 1.5f));
		pen.SetStartCap (LineCapRound);
		pen.SetEndCap (LineCapRound);

		float cx = close.X + close.Width / 2.0f;
		float cy = close.Y + close.Height / 2.0f;
		float k = S (c, 4.5f);

		graphics.DrawLine (&pen, PointF (cx - k, cy - k), PointF (cx + k, cy + k));
		graphics.DrawLine (&pen, PointF (cx + k, cy - k), PointF (cx - k, cy + k));

		AlertAdd (close, NW_AHIT_CLOSE);

		TextIn (c, v->time, RectF (pad, S (c, 2.0f), close.X - S (c, 10.0f) - pad, head_h), 12.0f, kInk3, kFont, StringAlignmentFar);
	}

	// program tile (caller draws the real icon inside)
	float ty = head_h + S (c, 6.0f);
	float ts = S (c, 48.0f);

	g_atile = RectF (pad, ty, ts, ts);

	FillRound (c, g_atile, S (c, 12.0f), v->hover == NW_AHIT_APP ? Color (255, 58, 30, 36) : kCrimsonTint);
	StrokeRound (c, g_atile, S (c, 12.0f), Color (255, 74, 36, 42), 1.0f);

	float tx = g_atile.GetRight () + S (c, 14.0f);
	float tw = w - pad - tx;

	{
		wchar_t title[160];

		swprintf_s (title, L"%s was blocked", v->app[0] ? v->app : L"A program");

		float title_w = std::min (MeasureWidth (c, title, 15.0f, kFontSemi) + S (c, 4.0f), tw);
		RectF tr (tx, ty - S (c, 1.0f), title_w, S (c, 22.0f));

		TextIn (c, title, tr, 15.0f, v->hover == NW_AHIT_APP ? kWhite : kInk, kFontSemi);

		RectF app_hot (g_atile.X, g_atile.Y, tr.GetRight () - g_atile.X, ts);

		AlertAdd (app_hot, NW_AHIT_APP);
	}

	{
		const wchar_t *sign = v->is_signloading ? L"Checking signature\x2026" : (v->signer[0] ? v->signer : L"Not signed");
		wchar_t sign_text[128];

		if (!v->is_signloading && v->signer[0])
			swprintf_s (sign_text, L"Signed by %s", v->signer);
		else
			wcscpy_s (sign_text, sign);

		float chip_w = v->is_panic ? MeasureWidth (c, L"Panic lockdown", 11.0f, kFontSemi) + S (c, 16.0f) : 0.0f;
		float sw = tw - (chip_w ? chip_w + S (c, 8.0f) : 0.0f);
		float stw = std::min (MeasureWidth (c, sign_text, 12.0f) + S (c, 4.0f), sw);

		TextIn (c, sign_text, RectF (tx, ty + S (c, 22.0f), stw, S (c, 18.0f)), 12.0f, (!v->is_signloading && v->signer[0]) ? kMintInk : kInk2);

		if (chip_w)
		{
			RectF chip (tx + stw + S (c, 8.0f), ty + S (c, 23.0f), chip_w, S (c, 17.0f));

			FillRound (c, chip, S (c, 5.0f), kCrimson);
			TextIn (c, L"Panic lockdown", chip, 11.0f, kWhite, kFontSemi, StringAlignmentCenter);
		}
	}

	{
		wchar_t line[256];

		if (v->port[0])
			swprintf_s (line, L"%s \x00B7 %s", v->target[0] ? v->target : L"\x2014", v->port);
		else
			wcscpy_s (line, v->target[0] ? v->target : L"\x2014");

		if (v->direction[0])
		{
			wcscat_s (line, L" \x00B7 ");
			wcscat_s (line, v->direction);
		}

		TextIn (c, line, RectF (tx, ty + S (c, 42.0f), tw, S (c, 18.0f)), 12.0f, kInkMono, kFontMono);
	}

	// main actions
	float by = ty + ts + S (c, 18.0f);
	float bh = S (c, 36.0f);
	float gap = S (c, 8.0f);
	float bw = (w - pad * 2.0f - gap * 2.0f) / 3.0f;

	AlertButton (c, v, RectF (pad, by, bw, bh), L"Allow", NW_AHIT_ALLOW, BtnSteel, false);
	AlertButton (c, v, RectF (pad + bw + gap, by, bw, bh), L"Allow for", NW_AHIT_ALLOW_FOR, BtnSecondary, true);
	AlertButton (c, v, RectF (pad + (bw + gap) * 2.0f, by, bw, bh), L"Block", NW_AHIT_BLOCK, BtnPrimary, false);

	// footer
	float fy = by + bh + S (c, 12.0f);

	HLine (c, 0.0f, w, fy, Color (255, 40, 36, 42));

	float lh = S (c, 28.0f);
	float ly = fy + (h - fy - lh) / 2.0f;
	float lx = pad - S (c, 10.0f);

	lx += AlertLink (c, v, lx, ly, lh, L"Rules", IcGrid, NW_AHIT_RULES, false, true);
	lx += AlertLink (c, v, lx, ly, lh, v->is_killed ? L"Process ended" : L"End process", IcBan, NW_AHIT_KILL, false, !v->is_killed);

	if (v->has_next)
		AlertLink (c, v, w - pad + S (c, 10.0f), ly, lh, L"Next", IcArrowRight, NW_AHIT_NEXT, true, true);
}

extern "C" INT NwAlert_HitTest (
	_In_ INT x,
	_In_ INT y
)
{
	PointF pt ((float)x, (float)y);

	for (int i = g_ahot_count - 1; i >= 0; i--)
	{
		if (g_ahot[i].r.Contains (pt))
			return g_ahot[i].part;
	}

	return NW_AHIT_NONE;
}

extern "C" BOOL NwAlert_GetRect (
	_In_ INT part,
	_Out_ PRECT rect
)
{
	RectF r;
	bool is_found = false;

	if (part == -1)
	{
		r = g_atile;
		is_found = (r.Width > 0.0f);
	}
	else
	{
		for (int i = 0; i < g_ahot_count; i++)
		{
			if (g_ahot[i].part == part)
			{
				r = g_ahot[i].r;
				is_found = true;
				break;
			}
		}
	}

	if (!is_found)
	{
		SetRectEmpty (rect);
		return FALSE;
	}

	rect->left = (LONG)r.X;
	rect->top = (LONG)r.Y;
	rect->right = (LONG)(r.X + r.Width);
	rect->bottom = (LONG)(r.Y + r.Height);

	return TRUE;
}
