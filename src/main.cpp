#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <dwmapi.h>
#include <objidl.h>
#include <gdiplus.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <wchar.h>

#include "resource.h"
#include "storage.h"

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(linker, "/manifestdependency:\"type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

#define HK_ID           1
#define TMR_FADE        2
#define TMR_CLIP        3
#define WM_TRAY         (WM_APP + 1)
#define WM_POPUP        (WM_APP + 2)
#define TRAY_ID         1001
#define IDC_FIND        101
#define IDC_LIST        102

#define IDM_OPEN        201
#define IDM_DEF         202
#define IDM_PAUSE       203
#define IDM_CLEAR       204
#define IDM_RUN         205
#define IDM_EXIT        206
#define IDM_TTL_0       210
#define IDM_TTL_7       211
#define IDM_TTL_30      212
#define IDM_LANG_AUTO   213
#define IDM_LANG_EN     214
#define IDM_LANG_RU     215
#define IDM_IGNORE      216
#define IDM_SZ_0        230
#define IDM_SZ_1        231
#define IDM_SZ_2        232
#define IDM_FONT_0      233
#define IDM_FONT_1      234
#define IDM_FONT_2      235
#define IDM_HK_CUSTOM   219
#define IDM_HK_BASE     220

#define IDM_PASTE       301
#define IDM_COPY        302
#define IDM_ONELINE     303
#define IDM_TRIM        304
#define IDM_UPPER       305
#define IDM_LOWER       306
#define IDM_OPEN_PATH   307
#define IDM_SAVE_PNG    308
#define IDM_COPY_PATHS  309
#define IDM_PIN         310
#define IDM_DEL         311

#define WND_W           380
#define WND_H           320
#define PAD             10
#define FIND_H          26
#define FOOT_H          20
#define ROW_H           36
#define MAX_KEEP        200
#define MAX_IMGS        15

#define APP_TITLE       L"clipboard"
#define REG_RUN         L"Software\\Microsoft\\Windows\\CurrentVersion\\Run"
#define REG_CFG         L"Software\\clipboard"
#define REG_THEME       L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize"

#define S(px)           MulDiv((px), g.dpi, 96)
#define TR(en, ru)      (g.isRu ? (ru) : (en))

struct HkPreset {
	UINT mod, vk;
	LPCWSTR text;
};

static const HkPreset g_hk[] = {
	{ MOD_CONTROL | MOD_SHIFT, 'V',      L"Ctrl+Shift+V" },
	{ MOD_ALT,                 'V',      L"Alt+V" },
	{ MOD_CONTROL | MOD_ALT,   'V',      L"Ctrl+Alt+V" },
	{ MOD_CONTROL | MOD_SHIFT, VK_OEM_3, L"Ctrl+Shift+~" },
};

static struct {
	HWND wnd, find, list, ql, bind, fg;
	WNDPROC oldFind, oldList;
	HICON ico;
	HFONT font, fontSm;
	HBRUSH brBg, brCard;
	NOTIFYICONDATAW nid;

	COLORREF bg, card, sel, brd, txt, mut, acc;
	BOOL isRu, defClip, paused, modal;
	int lang, dpi, ttl, alpha, clipRetry, wndSz, fontSz;
	DWORD selfSeq;
	UINT hkMod, hkVk;
	HHOOK hook;
	UINT cfSkip, cfStore;

	WCHAR path[MAX_PATH];
	ClipList store;
	int vis[MAX_KEEP];
	int nVis;
} g;

struct PmRow {
	int id;
	WCHAR text[96];
	BOOL chk;
	BOOL sep;
	int sub;
};

struct PmList {
	PmRow rows[16];
	int n;
	HWND wnd;
	int w, h, hot;
	int rowY[16], rowH[16];
};

static int WndW() { return g.wndSz == 0 ? 340 : (g.wndSz == 2 ? 460 : 380); }
static int WndH() { return g.wndSz == 0 ? 260 : (g.wndSz == 2 ? 400 : 320); }
static int RowH() { return g.fontSz == 0 ? 32 : (g.fontSz == 2 ? 40 : 36); }

static PmList g_pm[8];
static int g_nPm = 0;
static int g_pmCmd = 0;
static HHOOK g_mHook = NULL;
static HWND g_pmOwner = NULL;

static LRESULT CALLBACK MenuMouse(int code, WPARAM wp, LPARAM lp) {
	if (code == HC_ACTION && (wp == WM_LBUTTONDOWN || wp == WM_RBUTTONDOWN || wp == WM_MBUTTONDOWN)) {
		const MSLLHOOKSTRUCT* ms = (const MSLLHOOKSTRUCT*)lp;
		BOOL hit = FALSE;
		for (int i = 0; i < g_nPm; ++i) {
			if (!g_pm[i].wnd) continue;
			RECT rc{};
			GetWindowRect(g_pm[i].wnd, &rc);
			if (PtInRect(&rc, ms->pt)) { hit = TRUE; break; }
		}
		if (!hit) {
			g_pmCmd = -1;
			if (g_pmOwner) PostMessageW(g_pmOwner, WM_NULL, 0, 0);
		}
	}
	return CallNextHookEx(g_mHook, code, wp, lp);
}

static int PmNew() {
	int idx = g_nPm++;
	ZeroMemory(&g_pm[idx], sizeof(PmList));
	g_pm[idx].hot = -1;
	return idx;
}

static void PmAdd(int m, int id, LPCWSTR text, BOOL chk = FALSE, int sub = -1) {
	PmList* p = &g_pm[m];
	if (p->n >= 16) return;
	PmRow* r = &p->rows[p->n++];
	r->id = id;
	lstrcpynW(r->text, text, 96);
	r->chk = chk;
	r->sep = FALSE;
	r->sub = sub;
}

static void PmSep(int m) {
	PmList* p = &g_pm[m];
	if (p->n >= 16) return;
	PmRow* r = &p->rows[p->n++];
	r->id = 0;
	r->sep = TRUE;
	r->sub = -1;
}

static void PmCloseSubs(int m) {
	PmList* p = &g_pm[m];
	for (int i = 0; i < p->n; ++i) {
		int s = p->rows[i].sub;
		if (s >= 0 && g_pm[s].wnd) {
			PmCloseSubs(s);
			DestroyWindow(g_pm[s].wnd);
			g_pm[s].wnd = NULL;
			g_pm[s].hot = -1;
		}
	}
}

static void PmShow(int m, int x, int y, HWND owner, RECT* avoid = NULL) {
	PmList* p = &g_pm[m];
	HDC hdc = GetDC(g.wnd);
	HGDIOBJ old = SelectObject(hdc, g.font);
	int maxW = S(140);
	int cy = S(5);
	for (int i = 0; i < p->n; ++i) {
		PmRow* r = &p->rows[i];
		p->rowY[i] = cy;
		if (r->sep) {
			p->rowH[i] = S(9);
		} else {
			p->rowH[i] = S(26);
			WCHAR tmp[96]{};
			lstrcpynW(tmp, r->text, 96);
			WCHAR* tab = wcschr(tmp, L'\t');
			int w = 0;
			if (tab) {
				*tab = 0;
				SIZE s2{};
				GetTextExtentPoint32W(hdc, tab + 1, lstrlenW(tab + 1), &s2);
				w += s2.cx + S(22);
			}
			SIZE s1{};
			GetTextExtentPoint32W(hdc, tmp, lstrlenW(tmp), &s1);
			w += s1.cx + S(44) + (r->sub >= 0 ? S(14) : 0);
			if (w > maxW) maxW = w;
		}
		cy += p->rowH[i];
	}
	SelectObject(hdc, old);
	ReleaseDC(g.wnd, hdc);

	p->w = maxW;
	p->h = cy + S(5);

	POINT pt{ x, y };
	MONITORINFO mi{ sizeof(mi) };
	GetMonitorInfoW(MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST), &mi);
	if (x + p->w > mi.rcWork.right - 4)
		x = avoid ? (avoid->left - p->w - 2) : (mi.rcWork.right - p->w - 4);
	if (y + p->h > mi.rcWork.bottom - 4)
		y = avoid ? (mi.rcWork.bottom - p->h - 4) : (y - p->h);
	if (x < mi.rcWork.left + 4) x = mi.rcWork.left + 4;
	if (y < mi.rcWork.top + 4) y = mi.rcWork.top + 4;

	p->wnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"ClipMenu", L"",
		WS_POPUP, x, y, p->w, p->h, owner, NULL, GetModuleHandleW(NULL), NULL);
	if (p->wnd) {
		SetWindowLongPtrW(p->wnd, GWLP_USERDATA, (LONG_PTR)m);
		DWORD round = 2;
		DwmSetWindowAttribute(p->wnd, 33, &round, sizeof(round));
		ShowWindow(p->wnd, SW_SHOWNOACTIVATE);
	}
}

static LRESULT CALLBACK MenuProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
	int m = (int)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
	if (m < 0 || m >= g_nPm) return DefWindowProcW(hwnd, msg, wp, lp);
	PmList* p = &g_pm[m];

	switch (msg) {
	case WM_MOUSEMOVE: {
		int y = (short)HIWORD(lp);
		int nh = -1;
		for (int i = 0; i < p->n; ++i) {
			if (!p->rows[i].sep && y >= p->rowY[i] && y < p->rowY[i] + p->rowH[i]) {
				nh = i;
				break;
			}
		}
		if (nh != p->hot) {
			p->hot = nh;
			InvalidateRect(hwnd, NULL, FALSE);
			PmCloseSubs(m);
			if (nh >= 0 && p->rows[nh].sub >= 0) {
				RECT wr{};
				GetWindowRect(hwnd, &wr);
				PmShow(p->rows[nh].sub, wr.right + 2, wr.top + p->rowY[nh] - S(4), hwnd, &wr);
			}
		}
		TRACKMOUSEEVENT tme{ sizeof(tme), TME_LEAVE, hwnd, 0 };
		TrackMouseEvent(&tme);
		return 0;
	}
	case WM_MOUSELEAVE:
		if (p->hot >= 0 && p->rows[p->hot].sub < 0) {
			p->hot = -1;
			InvalidateRect(hwnd, NULL, FALSE);
		}
		return 0;
	case WM_LBUTTONUP:
		if (p->hot >= 0 && !p->rows[p->hot].sep && p->rows[p->hot].sub < 0 && p->rows[p->hot].id > 0)
			g_pmCmd = p->rows[p->hot].id;
		return 0;
	case WM_PAINT: {
		PAINTSTRUCT ps{};
		HDC hdc = BeginPaint(hwnd, &ps);
		RECT rc{};
		GetClientRect(hwnd, &rc);
		FillRect(hdc, &rc, g.brBg);

		SetBkMode(hdc, TRANSPARENT);
		HGDIOBJ oldF = SelectObject(hdc, g.font);

		for (int i = 0; i < p->n; ++i) {
			const PmRow* r = &p->rows[i];
			RECT rr{ S(4), p->rowY[i], rc.right - S(4), p->rowY[i] + p->rowH[i] };
			if (r->sep) {
				int sy = (rr.top + rr.bottom) / 2;
				HPEN pen = CreatePen(PS_SOLID, 1, g.brd);
				HGDIOBJ op = SelectObject(hdc, pen);
				MoveToEx(hdc, S(8), sy, NULL);
				LineTo(hdc, rc.right - S(8), sy);
				SelectObject(hdc, op);
				DeleteObject(pen);
				continue;
			}
			if (i == p->hot) {
				HBRUSH sb = CreateSolidBrush(g.sel);
				FillRect(hdc, &rr, sb);
				DeleteObject(sb);
			}
			if (r->chk) {
				SetTextColor(hdc, g.acc);
				RECT cr{ rr.left + S(4), rr.top, rr.left + S(20), rr.bottom };
				DrawTextW(hdc, L"\x2713", -1, &cr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
			}
			WCHAR tmp[96]{};
			lstrcpynW(tmp, r->text, 96);
			WCHAR* tab = wcschr(tmp, L'\t');
			if (tab) *tab = 0;

			SelectObject(hdc, g.font);
			SetTextColor(hdc, g.txt);
			RECT tr{ rr.left + S(22), rr.top, rr.right - S(12), rr.bottom };
			DrawTextW(hdc, tmp, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

			if (tab) {
				SelectObject(hdc, g.fontSm);
				SetTextColor(hdc, g.mut);
				RECT kr{ rr.left + S(22), rr.top, rr.right - S(8), rr.bottom };
				DrawTextW(hdc, tab + 1, -1, &kr, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
			}
			if (r->sub >= 0) {
				SelectObject(hdc, g.fontSm);
				SetTextColor(hdc, g.mut);
				RECT ar{ rr.right - S(16), rr.top, rr.right - S(4), rr.bottom };
				DrawTextW(hdc, L"\x25B8", -1, &ar, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
			}
		}
		SelectObject(hdc, oldF);

		HPEN pen = CreatePen(PS_SOLID, 1, g.brd);
		HGDIOBJ op = SelectObject(hdc, pen), ob = SelectObject(hdc, GetStockObject(NULL_BRUSH));
		Rectangle(hdc, 0, 0, rc.right, rc.bottom);
		SelectObject(hdc, ob);
		SelectObject(hdc, op);
		DeleteObject(pen);
		EndPaint(hwnd, &ps);
		return 0;
	}
	}
	return DefWindowProcW(hwnd, msg, wp, lp);
}

static int RunMenu(int root, int x, int y, HWND owner) {
	g.modal = TRUE;
	g_pmCmd = 0;
	g_pmOwner = owner;
	PmShow(root, x, y, owner);
	g_mHook = SetWindowsHookExW(WH_MOUSE_LL, MenuMouse, NULL, 0);

	MSG msg{};
	while (g_pmCmd == 0 && GetMessageW(&msg, NULL, 0, 0) > 0) {
		if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) {
			g_pmCmd = -1;
			break;
		} else if (msg.message == WM_ACTIVATEAPP && msg.wParam == FALSE) {
			g_pmCmd = -1;
			break;
		}
		TranslateMessage(&msg);
		DispatchMessageW(&msg);
	}

	if (g_mHook) {
		UnhookWindowsHookEx(g_mHook);
		g_mHook = NULL;
	}
	g_pmOwner = NULL;

	for (int i = g_nPm - 1; i >= 0; --i) {
		if (g_pm[i].wnd) {
			DestroyWindow(g_pm[i].wnd);
			g_pm[i].wnd = NULL;
		}
	}
	g_nPm = 0;
	g.modal = FALSE;
	if (g_pmCmd <= 0 && IsWindowVisible(g.wnd) && GetForegroundWindow() != g.wnd)
		ShowWindow(g.wnd, SW_HIDE);
	return g_pmCmd > 0 ? g_pmCmd : 0;
}

static ULONGLONG NowSec() {
	FILETIME ft{};
	GetSystemTimeAsFileTime(&ft);
	ULARGE_INTEGER u;
	u.LowPart = ft.dwLowDateTime;
	u.HighPart = ft.dwHighDateTime;
	return (u.QuadPart - 116444736000000000ULL) / 10000000ULL;
}

static void SaveDword(LPCWSTR name, DWORD val) {
	HKEY key = NULL;
	if (RegCreateKeyExW(HKEY_CURRENT_USER, REG_CFG, 0, NULL, 0, KEY_WRITE, NULL, &key, NULL) == ERROR_SUCCESS) {
		RegSetValueExW(key, name, 0, REG_DWORD, (const BYTE*)&val, sizeof(val));
		RegCloseKey(key);
	}
}

static void SetLang() {
	if (g.lang == 1)      g.isRu = FALSE;
	else if (g.lang == 2) g.isRu = TRUE;
	else                  g.isRu = PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_RUSSIAN;

	if (g.find)
		SendMessageW(g.find, EM_SETCUEBANNER, TRUE, (LPARAM)TR(L"Filter...  (Ctrl+1..9 quick paste)", L"Поиск...  (Ctrl+1..9 вставка)"));
}

static void SetTheme() {
	BOOL light = FALSE;
	HKEY key = NULL;
	if (RegOpenKeyExW(HKEY_CURRENT_USER, REG_THEME, 0, KEY_READ, &key) == ERROR_SUCCESS) {
		DWORD val = 0, sz = sizeof(val);
		if (RegQueryValueExW(key, L"AppsUseLightTheme", NULL, NULL, (BYTE*)&val, &sz) == ERROR_SUCCESS)
			light = val != 0;
		RegCloseKey(key);
	}

	if (light) {
		g.bg = RGB(246, 246, 249); g.card = RGB(255, 255, 255); g.sel = RGB(224, 234, 250);
		g.brd = RGB(212, 214, 222); g.txt = RGB(26, 28, 34); g.mut = RGB(110, 114, 128); g.acc = RGB(30, 110, 230);
	} else {
		g.bg = RGB(24, 24, 28); g.card = RGB(34, 34, 40); g.sel = RGB(52, 56, 70);
		g.brd = RGB(58, 58, 68); g.txt = RGB(236, 236, 242); g.mut = RGB(142, 144, 158); g.acc = RGB(100, 165, 255);
	}

	if (g.brBg) DeleteObject(g.brBg);
	if (g.brCard) DeleteObject(g.brCard);
	g.brBg = CreateSolidBrush(g.bg);
	g.brCard = CreateSolidBrush(g.card);

	BOOL dark = !light;
	if (g.wnd)  DwmSetWindowAttribute(g.wnd, 20, &dark, sizeof(dark));
	if (g.ql)   DwmSetWindowAttribute(g.ql, 20, &dark, sizeof(dark));
	if (g.bind) DwmSetWindowAttribute(g.bind, 20, &dark, sizeof(dark));
}

static DWORD DibOff(const BYTE* dib, DWORD sz) {
	if (!dib || sz < sizeof(BITMAPINFOHEADER)) return 0;
	const BITMAPINFOHEADER* bih = (const BITMAPINFOHEADER*)dib;
	DWORD pal = 0;
	if (bih->biBitCount <= 8)
		pal = (bih->biClrUsed ? bih->biClrUsed : (1U << bih->biBitCount)) * sizeof(RGBQUAD);
	else if (bih->biCompression == BI_BITFIELDS && bih->biSize == sizeof(BITMAPINFOHEADER))
		pal = 12; // 3 DWORD color masks follow BITMAPINFOHEADER
	DWORD off = bih->biSize + pal;
	return off < sz ? off : 0;
}

static void BlitDib(HDC hdc, const BYTE* dib, DWORD sz, int x, int y, int w, int h) {
	DWORD off = DibOff(dib, sz);
	if (off == 0) return;
	const BITMAPINFOHEADER* bih = (const BITMAPINFOHEADER*)dib;
	SetStretchBltMode(hdc, HALFTONE);
	StretchDIBits(hdc, x, y, w, h, 0, 0, bih->biWidth, abs(bih->biHeight),
		dib + off, (const BITMAPINFO*)dib, DIB_RGB_COLORS, SRCCOPY);
}

static void SortItems() {
	if (g.ttl > 0) {
		ULONGLONG now = NowSec(), maxAge = (ULONGLONG)g.ttl * 86400ULL;
		for (int i = g.store.n - 1; i >= 0; --i) {
			const ClipItem* it = &g.store.ptr[i];
			if (!it->pinned && now > it->ts && (now - it->ts) > maxAge)
				ListDel(&g.store, i);
		}
	}

	for (int i = 1; i < g.store.n; ++i) {
		ClipItem cur = g.store.ptr[i];
		int j = i;
		while (j > 0) {
			const ClipItem* prev = &g.store.ptr[j - 1];
			BOOL before = cur.pinned != prev->pinned ? cur.pinned > prev->pinned : cur.ts > prev->ts;
			if (!before) break;
			g.store.ptr[j] = g.store.ptr[j - 1];
			--j;
		}
		g.store.ptr[j] = cur;
	}

	int imgs = 0;
	for (int i = 0; i < g.store.n; ++i)
		if (g.store.ptr[i].is_img) ++imgs;
	for (int i = g.store.n - 1; i >= 0 && imgs > MAX_IMGS; --i) {
		if (g.store.ptr[i].is_img && !g.store.ptr[i].pinned) {
			ListDel(&g.store, i);
			--imgs;
		}
	}
	while (g.store.n > MAX_KEEP && !g.store.ptr[g.store.n - 1].pinned)
		ListDel(&g.store, g.store.n - 1);
}

static BOOL ReadColor(LPCWSTR src, DWORD totalLen, COLORREF* out);

static void IgnPath(WCHAR* out, DWORD cch) {
	lstrcpynW(out, g.path, cch);
	PathRemoveFileSpecW(out);
	lstrcatW(out, L"\\ignore.txt");
}

static BOOL SkipOwner() {
	HWND owner = GetClipboardOwner();
	if (!owner) owner = GetForegroundWindow();
	if (!owner) return FALSE;

	DWORD pid = 0;
	GetWindowThreadProcessId(owner, &pid);
	if (!pid || pid == GetCurrentProcessId()) return FALSE;

	HANDLE proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
	if (!proc) return FALSE;

	WCHAR full[MAX_PATH]{};
	DWORD sz = MAX_PATH;
	BOOL ok = QueryFullProcessImageNameW(proc, 0, full, &sz);
	CloseHandle(proc);
	if (!ok) return FALSE;

	LPCWSTR name = PathFindFileNameW(full);
	static const LPCWSTR builtIn[] = {
		L"keepass.exe", L"keepassxc.exe", L"bitwarden.exe", L"1password.exe", L"enpass.exe"
	};
	for (int i = 0; i < (int)_countof(builtIn); ++i) {
		if (_wcsicmp(name, builtIn[i]) == 0) return TRUE;
	}

	WCHAR ipath[MAX_PATH]{};
	IgnPath(ipath, MAX_PATH);
	HANDLE hf = CreateFileW(ipath, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
	if (hf == INVALID_HANDLE_VALUE) return FALSE;

	char buf[8192]{};
	DWORD rd = 0;
	BOOL r = ReadFile(hf, buf, sizeof(buf) - 1, &rd, NULL);
	CloseHandle(hf);
	if (!r || rd == 0) return FALSE;

	WCHAR wbuf[4096]{};
	int wn = MultiByteToWideChar(CP_UTF8, 0, buf, (int)rd, wbuf, 4095);
	if (wn <= 0) return FALSE;
	wbuf[wn] = 0;

	WCHAR* ctx = NULL;
	for (WCHAR* line = wcstok_s(wbuf, L"\r\n", &ctx); line; line = wcstok_s(NULL, L"\r\n", &ctx)) {
		while (*line == L' ' || *line == L'\t') ++line;
		if (!line[0] || line[0] == L'#') continue;
		int len = lstrlenW(line);
		while (len > 0 && (line[len - 1] == L' ' || line[len - 1] == L'\t')) line[--len] = 0;
		if (_wcsicmp(name, line) == 0) return TRUE;
	}
	return FALSE;
}

static void FillList() {
	WCHAR q[256]{};
	if (g.find) GetWindowTextW(g.find, q, 256);

	int kind = 0;
	LPCWSTR sub = q;
	if (_wcsnicmp(q, L"@img", 4) == 0 && (q[4] == 0 || q[4] == L' ')) {
		kind = 1;
		sub = q + 4;
	} else if (_wcsnicmp(q, L"@file", 5) == 0 && (q[5] == 0 || q[5] == L' ')) {
		kind = 2;
		sub = q + 5;
	} else if (_wcsnicmp(q, L"@color", 6) == 0 && (q[6] == 0 || q[6] == L' ')) {
		kind = 3;
		sub = q + 6;
	} else if (_wcsnicmp(q, L"@pin", 4) == 0 && (q[4] == 0 || q[4] == L' ')) {
		kind = 4;
		sub = q + 4;
	}
	while (*sub == L' ') ++sub;

	g.nVis = 0;
	for (int i = 0; i < g.store.n && g.nVis < MAX_KEEP; ++i) {
		const ClipItem* it = &g.store.ptr[i];
		if (kind == 1 && !it->is_img) continue;
		if (kind == 2 && !it->is_file) continue;
		if (kind == 3) {
			COLORREF tmp;
			if (it->is_img || it->is_file || !ReadColor(it->text, it->len, &tmp)) continue;
		}
		if (kind == 4 && !it->pinned) continue;

		BOOL ok = TRUE;
		LPCWSTR src = it->is_img ? L"image png screenshot" : it->text;
		for (LPCWSTR p = sub; *p; ) {
			while (*p == L' ' || *p == L'\t') ++p;
			if (!*p) break;
			WCHAR w[64]{};
			int n = 0;
			while (p[n] && p[n] != L' ' && p[n] != L'\t' && n < 63) {
				w[n] = p[n];
				++n;
			}
			w[n] = 0;
			p += n;
			if (!StrStrIW(src, w)) { ok = FALSE; break; }
		}
		if (ok) g.vis[g.nVis++] = i;
	}

	SendMessageW(g.list, LB_RESETCONTENT, 0, 0);
	for (int i = 0; i < g.nVis; ++i)
		SendMessageW(g.list, LB_ADDSTRING, 0, (LPARAM)L"");
	if (g.nVis > 0)
		SendMessageW(g.list, LB_SETCURSEL, 0, 0);
	if (g.wnd) {
		RECT sb{ S(WndW()) - S(PAD) - S(6), S(PAD) + S(FIND_H) + S(8), S(WndW()) - S(PAD), S(WndH()) - S(FOOT_H) - S(6) };
		InvalidateRect(g.wnd, &sb, FALSE);
	}
}

static void ResizeUI() {
	int fMain = g.fontSz == 0 ? 13 : (g.fontSz == 2 ? 17 : 15);
	int fSm = g.fontSz == 0 ? 11 : (g.fontSz == 2 ? 13 : 12);
	if (g.font) DeleteObject(g.font);
	if (g.fontSm) DeleteObject(g.fontSm);
	g.font = CreateFontW(-S(fMain), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
	g.fontSm = CreateFontW(-S(fSm), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");

	int w = S(WndW()), pad = S(PAD), sh = S(FIND_H), ly = pad + sh + S(8);
	int lh = S(WndH()) - ly - S(FOOT_H) - S(6);
	if (g.find) {
		SendMessageW(g.find, WM_SETFONT, (WPARAM)g.font, TRUE);
		MoveWindow(g.find, pad + S(6), pad + S(4), w - pad * 2 - S(12), sh - S(6), TRUE);
	}
	if (g.list) {
		MoveWindow(g.list, pad, ly, w - pad * 2 - S(6), lh, TRUE);
		SendMessageW(g.list, LB_SETITEMHEIGHT, 0, S(RowH()));
	}
}

static void KeyStr(UINT mod, UINT vk, WCHAR* out, size_t cch) {
	out[0] = 0;
	if (mod & MOD_CONTROL) wcscat_s(out, cch, L"Ctrl+");
	if (mod & MOD_ALT)     wcscat_s(out, cch, L"Alt+");
	if (mod & MOD_SHIFT)   wcscat_s(out, cch, L"Shift+");
	if (mod & MOD_WIN)     wcscat_s(out, cch, L"Win+");

	UINT sc = MapVirtualKeyW(vk, MAPVK_VK_TO_VSC) << 16;
	WCHAR name[32]{};
	if (GetKeyNameTextW((LONG)sc, name, 32) > 0)
		wcscat_s(out, cch, name);
	else
		swprintf_s(out + lstrlenW(out), cch - lstrlenW(out), L"0x%X", vk);
}

static LRESULT CALLBACK KeyHook(int code, WPARAM wp, LPARAM lp) {
	if (code == HC_ACTION && g.defClip) {
		const KBDLLHOOKSTRUCT* kb = (const KBDLLHOOKSTRUCT*)lp;
		if ((kb->flags & LLKHF_INJECTED) == 0 && kb->vkCode == 'V') {
			BOOL win = (GetAsyncKeyState(VK_LWIN) & 0x8000) || (GetAsyncKeyState(VK_RWIN) & 0x8000);
			BOOL other = (GetAsyncKeyState(VK_CONTROL) & 0x8000) || (GetAsyncKeyState(VK_SHIFT) & 0x8000) || (GetAsyncKeyState(VK_MENU) & 0x8000);
			if (win && !other) {
				if (wp == WM_KEYDOWN || wp == WM_SYSKEYDOWN) {
					// suppress Start Menu on Win key-up
					INPUT dummy[2]{};
					dummy[0].type = INPUT_KEYBOARD; dummy[0].ki.wVk = 0xFF;
					dummy[1].type = INPUT_KEYBOARD; dummy[1].ki.wVk = 0xFF; dummy[1].ki.dwFlags = KEYEVENTF_KEYUP;
					SendInput(2, dummy, sizeof(INPUT));
					PostMessageW(g.wnd, WM_POPUP, 0, 0);
				}
				return 1;
			}
		}
	}
	return CallNextHookEx(g.hook, code, wp, lp);
}

static void SetHook() {
	if (g.defClip) {
		UnregisterHotKey(g.wnd, HK_ID);
		if (!g.hook)
			g.hook = SetWindowsHookExW(WH_KEYBOARD_LL, KeyHook, GetModuleHandleW(NULL), 0);
	} else {
		if (g.hook) {
			UnhookWindowsHookEx(g.hook);
			g.hook = NULL;
		}
		UnregisterHotKey(g.wnd, HK_ID);
		RegisterHotKey(g.wnd, HK_ID, g.hkMod, g.hkVk);
	}

	if (g.paused) {
		swprintf_s(g.nid.szTip, TR(L"clipboard (paused)", L"clipboard (пауза)"));
	} else if (g.defClip) {
		swprintf_s(g.nid.szTip, L"clipboard (Win+V)");
	} else {
		WCHAR hk[64]{};
		KeyStr(g.hkMod, g.hkVk, hk, 64);
		swprintf_s(g.nid.szTip, L"clipboard (%s)", hk);
	}
	Shell_NotifyIconW(NIM_MODIFY, &g.nid);
}

static WCHAR* DupStr(LPCWSTR src, DWORD len) {
	WCHAR* p = (WCHAR*)HeapAlloc(GetProcessHeap(), 0, (SIZE_T)(len + 1) * sizeof(WCHAR));
	if (p) {
		if (len > 0) CopyMemory(p, src, len * sizeof(WCHAR));
		p[len] = 0;
	}
	return p;
}

static void GrabClip() {
	if (g.paused || GetClipboardSequenceNumber() == g.selfSeq || SkipOwner())
		return;
	if (!OpenClipboard(g.wnd)) {
		if (g.clipRetry < 5) {
			++g.clipRetry;
			SetTimer(g.wnd, TMR_CLIP, 50, NULL);
		}
		return;
	}
	g.clipRetry = 0;
	KillTimer(g.wnd, TMR_CLIP);

	BOOL skip = g.cfSkip && IsClipboardFormatAvailable(g.cfSkip);
	if (!skip && g.cfStore && IsClipboardFormatAvailable(g.cfStore)) {
		HANDLE h = GetClipboardData(g.cfStore);
		if (h) {
			DWORD* v = (DWORD*)GlobalLock(h);
			if (v && *v == 0) skip = TRUE;
			GlobalUnlock(h);
		}
	}

	ClipItem next{};
	BOOL got = FALSE;
	HANDLE heap = GetProcessHeap();

	if (!skip && IsClipboardFormatAvailable(CF_HDROP)) {
		HDROP hd = (HDROP)GetClipboardData(CF_HDROP);
		if (hd) {
			UINT cnt = DragQueryFileW(hd, 0xFFFFFFFF, NULL, 0);
			if (cnt > 256) cnt = 256;
			DWORD cap = 512, used = 0;
			WCHAR* buf = (WCHAR*)HeapAlloc(heap, 0, (SIZE_T)cap * sizeof(WCHAR));
			if (buf) {
				for (UINT i = 0; i < cnt; ++i) {
					WCHAR fp[MAX_PATH]{};
					DWORD flen = DragQueryFileW(hd, i, fp, MAX_PATH);
					if (flen == 0) continue;
					DWORD need = used + (used ? 1 : 0) + flen + 1;
					if (need > cap) {
						cap = need * 2;
						WCHAR* nb = (WCHAR*)HeapReAlloc(heap, 0, buf, (SIZE_T)cap * sizeof(WCHAR));
						if (!nb) break;
						buf = nb;
					}
					if (used > 0) buf[used++] = L'\n';
					CopyMemory(buf + used, fp, flen * sizeof(WCHAR));
					used += flen;
				}
				buf[used] = 0;
				if (used > 0) {
					next.text = buf;
					next.len = used;
					next.is_file = TRUE;
					got = TRUE;
				} else {
					HeapFree(heap, 0, buf);
				}
			}
		}
	} else if (!skip && IsClipboardFormatAvailable(CF_UNICODETEXT)) {
		HANDLE h = GetClipboardData(CF_UNICODETEXT);
		if (h) {
			LPCWSTR p = (LPCWSTR)GlobalLock(h);
			if (p) {
				DWORD len = (DWORD)lstrlenW(p);
				for (DWORD i = 0; i < len; ++i) {
					if (!iswspace(p[i])) { got = TRUE; break; }
				}
				if (got && len <= 1024 * 1024) {
					next.text = DupStr(p, len);
					next.len = len;
					got = next.text != NULL;
				} else {
					got = FALSE;
				}
				GlobalUnlock(h);
			}
		}
	} else if (!skip && IsClipboardFormatAvailable(CF_DIB)) {
		HANDLE h = GetClipboardData(CF_DIB);
		if (h) {
			SIZE_T sz = GlobalSize(h);
			if (sz >= sizeof(BITMAPINFOHEADER) && sz <= 32 * 1024 * 1024) {
				const BYTE* p = (const BYTE*)GlobalLock(h);
				if (p) {
					const BITMAPINFOHEADER* bih = (const BITMAPINFOHEADER*)p;
					if (bih->biSize >= sizeof(BITMAPINFOHEADER) && bih->biWidth > 0 && bih->biHeight != 0) {
						next.dib = (BYTE*)HeapAlloc(heap, 0, sz);
						if (next.dib) {
							CopyMemory(next.dib, p, sz);
							next.dib_sz = (DWORD)sz;
							next.is_img = TRUE;
							next.w = bih->biWidth;
							next.h = bih->biHeight < 0 ? -bih->biHeight : bih->biHeight;
							got = TRUE;
						}
					}
					GlobalUnlock(h);
				}
			}
		}
	}
	CloseClipboard();
	if (!got) return;

	if (next.is_img || next.is_file) {
		const BYTE* p = next.is_img ? next.dib : (const BYTE*)next.text;
		DWORD len = next.is_img ? next.dib_sz : next.len * sizeof(WCHAR);
		ULONGLONG h64 = 14695981039346656037ULL;
		for (DWORD i = 0; i < len; ++i) { h64 ^= p[i]; h64 *= 1099511628211ULL; }
		next.hash = h64;
	}

	BOOL pinned = FALSE;
	for (int i = 0; i < g.store.n; ++i) {
		const ClipItem* it = &g.store.ptr[i];
		BOOL same = (next.is_img || next.is_file)
			? (it->is_img == next.is_img && it->is_file == next.is_file && it->hash == next.hash)
			: (!it->is_img && !it->is_file && it->len == next.len && lstrcmpW(it->text, next.text) == 0);
		if (same) {
			pinned = it->pinned;
			ListDel(&g.store, i);
			break;
		}
	}

	next.pinned = pinned;
	next.ts = NowSec();
	if (!ListPush(&g.store, &next)) { ItemFree(&next); return; }
	SortItems();
	HistorySave(g.path, &g.store);
	if (IsWindowVisible(g.wnd)) FillList();
}

static void ShowPreview(BOOL toggle) {
	if (!g.ql) return;
	if (toggle && IsWindowVisible(g.ql)) { ShowWindow(g.ql, SW_HIDE); return; }
	if (!toggle && !IsWindowVisible(g.ql)) return;

	int sel = g.list ? (int)SendMessageW(g.list, LB_GETCURSEL, 0, 0) : -1;
	if (sel < 0 || sel >= g.nVis) { ShowWindow(g.ql, SW_HIDE); return; }

	RECT wr{};
	GetWindowRect(g.wnd, &wr);
	MONITORINFO mi{ sizeof(mi) };
	GetMonitorInfoW(MonitorFromWindow(g.wnd, MONITOR_DEFAULTTONEAREST), &mi);

	int qw = S(340), qh = S(260), x = wr.right + S(8), y = wr.top;
	if (x + qw > mi.rcWork.right) x = wr.left - qw - S(8);
	if (y + qh > mi.rcWork.bottom) y = mi.rcWork.bottom - qh - 8;

	SetWindowPos(g.ql, HWND_TOPMOST, x, y, qw, qh, SWP_NOACTIVATE | SWP_SHOWWINDOW);
	InvalidateRect(g.ql, NULL, TRUE);
}

static void HideWnd() {
	if (g.ql && IsWindowVisible(g.ql)) ShowWindow(g.ql, SW_HIDE);
	if (!IsWindowVisible(g.wnd)) return;
	KillTimer(g.wnd, TMR_FADE);
	ShowWindow(g.wnd, SW_HIDE);
}

static void ShowWnd() {
	if (IsWindowVisible(g.wnd)) { HideWnd(); return; }

	SetTheme();
	g.fg = GetForegroundWindow();
	SetWindowTextW(g.find, L"");
	FillList();

	POINT pt{};
	GetCursorPos(&pt);
	int caretTop = pt.y;
	BOOL hasCaret = FALSE;
	if (g.fg) {
		GUITHREADINFO gti{ sizeof(gti) };
		if (GetGUIThreadInfo(GetWindowThreadProcessId(g.fg, NULL), &gti) &&
			gti.hwndCaret && (gti.rcCaret.right > gti.rcCaret.left || gti.rcCaret.bottom > gti.rcCaret.top)) {
			POINT cp{ gti.rcCaret.left, gti.rcCaret.bottom };
			POINT ct{ gti.rcCaret.left, gti.rcCaret.top };
			ClientToScreen(gti.hwndCaret, &cp);
			ClientToScreen(gti.hwndCaret, &ct);
			pt = cp;
			caretTop = ct.y;
			hasCaret = TRUE;
		}
	}

	MONITORINFO mi{ sizeof(mi) };
	GetMonitorInfoW(MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST), &mi);

	int w = S(WndW()), h = S(WndH());
	int x = pt.x + S(16);
	int y = pt.y + S(16);
	if (x + w > mi.rcWork.right - 8)
		x = pt.x - w - S(12);
	if (y + h > mi.rcWork.bottom - 8)
		y = (hasCaret ? caretTop : pt.y) - h - S(12);
	if (x < mi.rcWork.left + 8) x = mi.rcWork.left + 8;
	if (y < mi.rcWork.top + 8) y = mi.rcWork.top + 8;

	BOOL anim = TRUE;
	SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &anim, 0);
	g.alpha = anim ? 110 : 255;
	SetLayeredWindowAttributes(g.wnd, 0, (BYTE)g.alpha, LWA_ALPHA);
	SetWindowPos(g.wnd, HWND_TOPMOST, x, y, w, h, SWP_SHOWWINDOW);
	if (anim) SetTimer(g.wnd, TMR_FADE, 15, NULL);

	SetForegroundWindow(g.wnd);
	SetFocus(g.find);
}

static void PutClip(UINT fmt, const void* data, size_t bytes, BOOL paste) {
	if (OpenClipboard(g.wnd)) {
		EmptyClipboard();
		HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes);
		if (mem) {
			CopyMemory(GlobalLock(mem), data, bytes);
			GlobalUnlock(mem);
			if (!SetClipboardData(fmt, mem))
				GlobalFree(mem);
		}
		CloseClipboard();
		g.selfSeq = GetClipboardSequenceNumber();
	}

	HideWnd();
	if (!paste || !g.fg || !IsWindow(g.fg)) return;

	SetForegroundWindow(g.fg);
	Sleep(40);

	// release Shift/Alt if still held from the hotkey before sending Ctrl+V
	INPUT in[6]{};
	int n = 0;
	if (GetAsyncKeyState(VK_SHIFT) & 0x8000) { in[n].type = INPUT_KEYBOARD; in[n].ki.wVk = VK_SHIFT; in[n++].ki.dwFlags = KEYEVENTF_KEYUP; }
	if (GetAsyncKeyState(VK_MENU) & 0x8000)  { in[n].type = INPUT_KEYBOARD; in[n].ki.wVk = VK_MENU;  in[n++].ki.dwFlags = KEYEVENTF_KEYUP; }
	in[n].type = INPUT_KEYBOARD; in[n++].ki.wVk = VK_CONTROL;
	in[n].type = INPUT_KEYBOARD; in[n++].ki.wVk = 'V';
	in[n].type = INPUT_KEYBOARD; in[n].ki.wVk = 'V';        in[n++].ki.dwFlags = KEYEVENTF_KEYUP;
	in[n].type = INPUT_KEYBOARD; in[n].ki.wVk = VK_CONTROL; in[n++].ki.dwFlags = KEYEVENTF_KEYUP;
	SendInput((UINT)n, in, sizeof(INPUT));
}

static void PasteIdx(int row, BOOL paste) {
	if (row < 0 || row >= g.nVis) return;
	const ClipItem* it = &g.store.ptr[g.vis[row]];
	if (it->is_img) {
		PutClip(CF_DIB, it->dib, it->dib_sz, paste);
	} else if (it->is_file) {
		SIZE_T bytes = sizeof(DROPFILES) + (SIZE_T)(it->len + 2) * sizeof(WCHAR);
		BYTE* buf = (BYTE*)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, bytes);
		if (!buf) return;
		DROPFILES* df = (DROPFILES*)buf;
		df->pFiles = sizeof(DROPFILES);
		df->fWide = TRUE;
		WCHAR* dst = (WCHAR*)(buf + sizeof(DROPFILES));
		for (DWORD i = 0; i < it->len; ++i)
			dst[i] = (it->text[i] == L'\n') ? 0 : it->text[i];
		PutClip(CF_HDROP, buf, bytes, paste);
		HeapFree(GetProcessHeap(), 0, buf);
	} else {
		PutClip(CF_UNICODETEXT, it->text, (SIZE_T)(it->len + 1) * sizeof(WCHAR), paste);
	}
}

static void ExportPng(const ClipItem* it) {
	DWORD off = DibOff(it->dib, it->dib_sz);
	if (!it->is_img || off == 0) return;

	WCHAR file[MAX_PATH] = L"clip.png";
	OPENFILENAMEW ofn{ sizeof(ofn) };
	ofn.hwndOwner = g.wnd;
	ofn.lpstrFilter = L"PNG Image (*.png)\0*.png\0";
	ofn.lpstrFile = file;
	ofn.nMaxFile = MAX_PATH;
	ofn.lpstrDefExt = L"png";
	ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;

	g.modal = TRUE;
	BOOL ok = GetSaveFileNameW(&ofn);
	g.modal = FALSE;
	if (!ok) return;

	Gdiplus::Bitmap bmp((const BITMAPINFO*)it->dib, it->dib + off);
	UINT num = 0, sz = 0;
	Gdiplus::GetImageEncodersSize(&num, &sz);
	if (sz == 0) return;

	BYTE* buf = (BYTE*)HeapAlloc(GetProcessHeap(), 0, sz);
	if (!buf) return;
	Gdiplus::ImageCodecInfo* enc = (Gdiplus::ImageCodecInfo*)buf;
	Gdiplus::GetImageEncoders(num, sz, enc);
	for (UINT i = 0; i < num; ++i) {
		if (lstrcmpW(enc[i].MimeType, L"image/png") == 0) {
			bmp.Save(file, &enc[i].Clsid, NULL);
			break;
		}
	}
	HeapFree(GetProcessHeap(), 0, buf);
}

static void ItemMenu(int row, POINT pt) {
	if (row < 0 || row >= g.nVis) return;
	const ClipItem* it = &g.store.ptr[g.vis[row]];

	g_nPm = 0;
	int menu = PmNew();
	PmAdd(menu, IDM_PASTE, TR(L"Paste\tEnter", L"Вставить\tEnter"));
	PmAdd(menu, IDM_COPY, TR(L"Copy only\tShift+Enter", L"Только скопировать\tShift+Enter"));
	PmSep(menu);

	if (it->is_img) {
		PmAdd(menu, IDM_SAVE_PNG, TR(L"Save as PNG...", L"Сохранить как PNG..."));
	} else if (it->is_file) {
		PmAdd(menu, IDM_COPY_PATHS, TR(L"Copy paths", L"Копировать пути"));
		if (!wcschr(it->text, L'\n'))
			PmAdd(menu, IDM_OPEN_PATH, TR(L"Open", L"Открыть"));
	} else {
		PmAdd(menu, IDM_ONELINE, TR(L"Paste single-line", L"Вставить в одну строку"));
		PmAdd(menu, IDM_TRIM, TR(L"Paste trimmed", L"Убрать пробелы по краям"));
		PmAdd(menu, IDM_UPPER, TR(L"Paste UPPERCASE", L"Вставить ВЕРХНИМ"));
		PmAdd(menu, IDM_LOWER, TR(L"Paste lowercase", L"Вставить нижним"));

		BOOL canOpen = it->len <= 512 && !wcschr(it->text, L'\n') &&
			(_wcsnicmp(it->text, L"http://", 7) == 0 ||
			 _wcsnicmp(it->text, L"https://", 8) == 0 ||
			 GetFileAttributesW(it->text) != INVALID_FILE_ATTRIBUTES);
		if (canOpen) {
			PmSep(menu);
			PmAdd(menu, IDM_OPEN_PATH, TR(L"Open URL / Path", L"Открыть ссылку / путь"));
		}
	}

	PmSep(menu);
	PmAdd(menu, IDM_PIN, it->pinned ? TR(L"Unpin\tCtrl+P", L"Открепить\tCtrl+P") : TR(L"Pin\tCtrl+P", L"Закрепить\tCtrl+P"));
	PmAdd(menu, IDM_DEL, TR(L"Delete\tDel", L"Удалить\tDel"));

	int cmd = RunMenu(menu, pt.x, pt.y, g.wnd);

	if (cmd == IDM_PASTE || cmd == IDM_COPY) {
		PasteIdx(row, cmd == IDM_PASTE);
	} else if (cmd == IDM_COPY_PATHS) {
		PutClip(CF_UNICODETEXT, it->text, (SIZE_T)(it->len + 1) * sizeof(WCHAR), FALSE);
	} else if (cmd >= IDM_ONELINE && cmd <= IDM_LOWER) {
		WCHAR* t = DupStr(it->text, it->len);
		if (!t) return;
		DWORD outLen = it->len;
		if (cmd == IDM_ONELINE) {
			DWORD j = 0;
			BOOL sp = FALSE;
			for (DWORD i = 0; i < it->len; ++i) {
				if (iswspace(t[i])) { if (!sp && j > 0) { t[j++] = L' '; sp = TRUE; } }
				else { t[j++] = t[i]; sp = FALSE; }
			}
			t[j] = 0;
			outLen = j;
		} else if (cmd == IDM_TRIM) {
			DWORD a = 0, b = it->len;
			while (a < b && iswspace(t[a])) ++a;
			while (b > a && iswspace(t[b - 1])) --b;
			outLen = b - a;
			MoveMemory(t, t + a, outLen * sizeof(WCHAR));
			t[outLen] = 0;
		} else if (cmd == IDM_UPPER) {
			CharUpperBuffW(t, outLen);
		} else {
			CharLowerBuffW(t, outLen);
		}
		PutClip(CF_UNICODETEXT, t, (SIZE_T)(outLen + 1) * sizeof(WCHAR), TRUE);
		HeapFree(GetProcessHeap(), 0, t);
	} else if (cmd == IDM_OPEN_PATH) {
		HideWnd();
		ShellExecuteW(NULL, L"open", it->text, NULL, NULL, SW_SHOWNORMAL);
	} else if (cmd == IDM_SAVE_PNG) {
		ExportPng(it);
	} else if (cmd == IDM_PIN) {
		g.store.ptr[g.vis[row]].pinned = !g.store.ptr[g.vis[row]].pinned;
		SortItems();
		HistorySave(g.path, &g.store);
		FillList();
	} else if (cmd == IDM_DEL) {
		ListDel(&g.store, g.vis[row]);
		HistorySave(g.path, &g.store);
		FillList();
		if (g.nVis > 0)
			SendMessageW(g.list, LB_SETCURSEL, row < g.nVis ? row : g.nVis - 1, 0);
	}
}

static BOOL OnKey(WPARAM wp, BOOL fromFind) {
	BOOL ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
	BOOL shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;

	if (wp == VK_ESCAPE) { HideWnd(); return TRUE; }
	if (wp == VK_RETURN) { PasteIdx((int)SendMessageW(g.list, LB_GETCURSEL, 0, 0), !shift); return TRUE; }
	if (ctrl && wp >= '1' && wp <= '9') { PasteIdx((int)(wp - '1'), TRUE); return TRUE; }
	if (wp == VK_SPACE && (!fromFind || GetWindowTextLengthW(g.find) == 0)) { ShowPreview(TRUE); return TRUE; }

	if (wp == VK_DOWN || wp == VK_UP) {
		if (g.nVis > 0) {
			int cur = (int)SendMessageW(g.list, LB_GETCURSEL, 0, 0);
			if (cur < 0) cur = 0;
			int next = cur + (wp == VK_DOWN ? 1 : -1);
			if (next < 0) next = 0;
			if (next >= g.nVis) next = g.nVis - 1;
			SendMessageW(g.list, LB_SETCURSEL, next, 0);
			ShowPreview(FALSE);
		}
		return TRUE;
	}
	if (wp == VK_DELETE && (!fromFind || ctrl || GetWindowTextLengthW(g.find) == 0)) {
		int sel = (int)SendMessageW(g.list, LB_GETCURSEL, 0, 0);
		if (sel >= 0 && sel < g.nVis) {
			ListDel(&g.store, g.vis[sel]);
			HistorySave(g.path, &g.store);
			FillList();
			if (g.nVis > 0)
				SendMessageW(g.list, LB_SETCURSEL, sel < g.nVis ? sel : g.nVis - 1, 0);
		}
		return TRUE;
	}
	if (ctrl && wp == 'P') {
		int sel = (int)SendMessageW(g.list, LB_GETCURSEL, 0, 0);
		if (sel >= 0 && sel < g.nVis) {
			g.store.ptr[g.vis[sel]].pinned = !g.store.ptr[g.vis[sel]].pinned;
			SortItems();
			HistorySave(g.path, &g.store);
			FillList();
		}
		return TRUE;
	}
	return FALSE;
}

static LRESULT CALLBACK PreviewProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
	if (msg != WM_PAINT) return DefWindowProcW(hwnd, msg, wp, lp);

	PAINTSTRUCT ps{};
	HDC hdc = BeginPaint(hwnd, &ps);
	RECT rc{};
	GetClientRect(hwnd, &rc);
	FillRect(hdc, &rc, g.brBg);

	HPEN pen = CreatePen(PS_SOLID, 1, g.brd);
	HGDIOBJ oldP = SelectObject(hdc, pen), oldB = SelectObject(hdc, GetStockObject(NULL_BRUSH));
	Rectangle(hdc, 0, 0, rc.right, rc.bottom);
	SelectObject(hdc, oldB);
	SelectObject(hdc, oldP);
	DeleteObject(pen);

	int sel = g.list ? (int)SendMessageW(g.list, LB_GETCURSEL, 0, 0) : -1;
	if (sel >= 0 && sel < g.nVis) {
		const ClipItem* it = &g.store.ptr[g.vis[sel]];
		RECT inner{ S(10), S(10), rc.right - S(10), rc.bottom - S(10) };
		if (it->is_img) {
			int mw = inner.right - inner.left, mh = inner.bottom - inner.top;
			int dw = it->w > 0 ? it->w : mh, dh = it->h > 0 ? it->h : mh;
			float sc = (float)mw / dw < (float)mh / dh ? (float)mw / dw : (float)mh / dh;
			if (sc > 1.0f) sc = 1.0f;
			int rw = (int)(dw * sc), rh = (int)(dh * sc);
			if (rw < 1) rw = 1;
			if (rh < 1) rh = 1;
			BlitDib(hdc, it->dib, it->dib_sz, inner.left + (mw - rw) / 2, inner.top + (mh - rh) / 2, rw, rh);
		} else {
			SetBkMode(hdc, TRANSPARENT);
			HGDIOBJ oldF = SelectObject(hdc, g.fontSm);
			SetTextColor(hdc, g.txt);
			int len = (int)(it->len < 2000 ? it->len : 2000);
			DrawTextW(hdc, it->text, len, &inner, DT_LEFT | DT_TOP | DT_WORDBREAK | DT_END_ELLIPSIS | DT_NOPREFIX);
			SelectObject(hdc, oldF);
		}
	}
	EndPaint(hwnd, &ps);
	return 0;
}

static LRESULT CALLBACK BindProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
	if (msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN) {
		UINT vk = (UINT)wp;
		if (vk == VK_ESCAPE) { ShowWindow(hwnd, SW_HIDE); return 0; }
		if (vk == VK_CONTROL || vk == VK_SHIFT || vk == VK_MENU || vk == VK_LWIN || vk == VK_RWIN) return 0;

		UINT mod = 0;
		if (GetKeyState(VK_CONTROL) & 0x8000) mod |= MOD_CONTROL;
		if (GetKeyState(VK_SHIFT) & 0x8000)   mod |= MOD_SHIFT;
		if (GetKeyState(VK_MENU) & 0x8000)    mod |= MOD_ALT;
		if ((GetKeyState(VK_LWIN) & 0x8000) || (GetKeyState(VK_RWIN) & 0x8000)) mod |= MOD_WIN;
		if (mod == 0) return 0;

		g.hkMod = mod;
		g.hkVk = vk;
		SaveDword(L"HotkeyMod", g.hkMod);
		SaveDword(L"HotkeyVk", g.hkVk);
		SetHook();
		ShowWindow(hwnd, SW_HIDE);
		return 0;
	}
	if (msg == WM_ACTIVATE && LOWORD(wp) == WA_INACTIVE) { ShowWindow(hwnd, SW_HIDE); return 0; }
	if (msg == WM_PAINT) {
		PAINTSTRUCT ps{};
		HDC hdc = BeginPaint(hwnd, &ps);
		RECT rc{};
		GetClientRect(hwnd, &rc);
		FillRect(hdc, &rc, g.brCard);

		HPEN pen = CreatePen(PS_SOLID, 1, g.acc);
		HGDIOBJ oldP = SelectObject(hdc, pen), oldB = SelectObject(hdc, GetStockObject(NULL_BRUSH));
		Rectangle(hdc, 0, 0, rc.right, rc.bottom);
		SelectObject(hdc, oldB);
		SelectObject(hdc, oldP);
		DeleteObject(pen);

		SetBkMode(hdc, TRANSPARENT);
		HGDIOBJ oldF = SelectObject(hdc, g.font);
		SetTextColor(hdc, g.txt);
		DrawTextW(hdc, TR(L"Press new hotkey...  (Esc to cancel)", L"Нажми хоткей...  (Esc - отмена)"), -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
		SelectObject(hdc, oldF);
		EndPaint(hwnd, &ps);
		return 0;
	}
	return DefWindowProcW(hwnd, msg, wp, lp);
}

static LRESULT CALLBACK EditProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
	if (msg == WM_KEYDOWN && OnKey(wp, TRUE)) return 0;
	if (msg == WM_CHAR && (wp == '\r' || wp == '\n' || wp == 27 || wp == 16 || (wp == ' ' && GetWindowTextLengthW(hwnd) == 0))) return 0;
	return CallWindowProcW(g.oldFind, hwnd, msg, wp, lp);
}

static LRESULT CALLBACK ListProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
	if (msg == WM_MOUSEWHEEL) {
		RECT lr{};
		GetClientRect(hwnd, &lr);
		int vis = (lr.bottom - lr.top) / S(RowH());
		if (vis < 1) vis = 1;
		int maxTop = g.nVis > vis ? g.nVis - vis : 0;
		int top = (int)SendMessageW(hwnd, LB_GETTOPINDEX, 0, 0);
		int step = (GET_WHEEL_DELTA_WPARAM(wp) > 0) ? -2 : 2;
		top += step;
		if (top < 0) top = 0;
		if (top > maxTop) top = maxTop;
		SendMessageW(hwnd, LB_SETTOPINDEX, top, 0);
		RECT sb{ S(WndW()) - S(PAD) - S(6), S(PAD) + S(FIND_H) + S(8), S(WndW()) - S(PAD), S(WndH()) - S(FOOT_H) - S(6) };
		InvalidateRect(g.wnd, &sb, FALSE);
		return 0;
	}
	if (msg == WM_KEYDOWN && OnKey(wp, FALSE)) {
		RECT sb{ S(WndW()) - S(PAD) - S(6), S(PAD) + S(FIND_H) + S(8), S(WndW()) - S(PAD), S(WndH()) - S(FOOT_H) - S(6) };
		InvalidateRect(g.wnd, &sb, FALSE);
		return 0;
	}
	if (msg == WM_CHAR && (wp == '\r' || wp == '\n' || wp == 27 || wp == 16)) return 0;

	if (msg == WM_MOUSEMOVE) {
		LRESULT hit = SendMessageW(hwnd, LB_ITEMFROMPOINT, 0, lp);
		if (HIWORD(hit) == 0 && (int)LOWORD(hit) != (int)SendMessageW(hwnd, LB_GETCURSEL, 0, 0)) {
			SendMessageW(hwnd, LB_SETCURSEL, LOWORD(hit), 0);
			ShowPreview(FALSE);
		}
	} else if (msg == WM_LBUTTONUP) {
		LRESULT hit = SendMessageW(hwnd, LB_ITEMFROMPOINT, 0, lp);
		if (HIWORD(hit) == 0) { PasteIdx(LOWORD(hit), !(GetKeyState(VK_SHIFT) & 0x8000)); return 0; }
	} else if (msg == WM_RBUTTONUP) {
		LRESULT hit = SendMessageW(hwnd, LB_ITEMFROMPOINT, 0, lp);
		if (HIWORD(hit) == 0) {
			int row = LOWORD(hit);
			SendMessageW(hwnd, LB_SETCURSEL, row, 0);
			POINT pt{ (short)LOWORD(lp), (short)HIWORD(lp) };
			ClientToScreen(hwnd, &pt);
			ItemMenu(row, pt);
			return 0;
		}
	}
	return CallWindowProcW(g.oldList, hwnd, msg, wp, lp);
}

static BOOL ReadColor(LPCWSTR src, DWORD totalLen, COLORREF* out) {
	DWORD a = 0, b = totalLen;
	while (a < b && iswspace(src[a])) ++a;
	while (b > a && iswspace(src[b - 1])) --b;
	DWORD len = b - a;
	if (len == 0 || len > 40) return FALSE;

	LPCWSTR s = src + a;
	if (s[0] == L'#' && (len == 7 || len == 4)) {
		WCHAR* end = NULL;
		unsigned long v = wcstoul(s + 1, &end, 16);
		if (end != s + len) return FALSE;
		*out = (len == 7)
			? RGB((v >> 16) & 0xFF, (v >> 8) & 0xFF, v & 0xFF)
			: RGB(((v >> 8) & 0xF) * 17, ((v >> 4) & 0xF) * 17, (v & 0xF) * 17);
		return TRUE;
	}

	if (_wcsnicmp(s, L"rgb(", 4) == 0 || _wcsnicmp(s, L"rgba(", 5) == 0) {
		LPCWSTR p = wcschr(s, L'(');
		int r = -1, gch = -1, bl = -1;
		if (p && swscanf_s(p + 1, L" %d , %d , %d", &r, &gch, &bl) == 3 &&
			r >= 0 && r <= 255 && gch >= 0 && gch <= 255 && bl >= 0 && bl <= 255) {
			*out = RGB(r, gch, bl);
			return TRUE;
		}
	}
	return FALSE;
}

static void DrawRow(const DRAWITEMSTRUCT* dis) {
	if (dis->itemID == (UINT)-1 || (int)dis->itemID >= g.nVis) return;

	const ClipItem* it = &g.store.ptr[g.vis[dis->itemID]];
	HDC hdc = dis->hDC;
	RECT rc = dis->rcItem;

	HBRUSH bg = CreateSolidBrush((dis->itemState & ODS_SELECTED) ? g.sel : g.bg);
	FillRect(hdc, &rc, bg);
	DeleteObject(bg);

	if (it->pinned) {
		RECT bar{ rc.left + S(4), rc.top + S(8), rc.left + S(7), rc.bottom - S(8) };
		HBRUSH acc = CreateSolidBrush(g.acc);
		FillRect(hdc, &bar, acc);
		DeleteObject(acc);
	}

	SetBkMode(hdc, TRANSPARENT);
	int lx = rc.left + S(12);
	HGDIOBJ oldF = SelectObject(hdc, g.fontSm);
	SetTextColor(hdc, g.mut);
	WCHAR idxBuf[12]{};
	int idxLen = swprintf_s(idxBuf, L"%u", dis->itemID + 1);
	RECT ir{ lx, rc.top, lx + S(22), rc.bottom };
	DrawTextW(hdc, idxBuf, idxLen, &ir, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
	lx += S(28);

	SelectObject(hdc, g.font);
	SetTextColor(hdc, g.txt);
	if (it->is_img) {
		int th = (rc.bottom - rc.top) - S(12);
		int tw = it->h > 0 ? (th * it->w) / it->h : th;
		if (tw < th) tw = th;
		if (tw > S(56)) tw = S(56);
		BlitDib(hdc, it->dib, it->dib_sz, lx, rc.top + S(6), tw, th);

		WCHAR lbl[64]{};
		swprintf_s(lbl, TR(L"Image  (%dx%d)", L"Картинка  (%dx%d)"), it->w, it->h);
		RECT tr{ lx + tw + S(10), rc.top + S(6), rc.right - S(84), rc.bottom - S(6) };
		DrawTextW(hdc, lbl, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
	} else if (it->is_file) {
		int count = 1;
		for (DWORD i = 0; i < it->len; ++i)
			if (it->text[i] == L'\n') ++count;
		WCHAR first[MAX_PATH]{};
		LPCWSTR nl = wcschr(it->text, L'\n');
		DWORD flen = nl ? (DWORD)(nl - it->text) : it->len;
		if (flen >= MAX_PATH) flen = MAX_PATH - 1;
		CopyMemory(first, it->text, flen * sizeof(WCHAR));
		first[flen] = 0;
		LPCWSTR name = PathFindFileNameW(first);

		WCHAR lbl[MAX_PATH + 32]{};
		if (count == 1) swprintf_s(lbl, L"[FILE] %s", name);
		else            swprintf_s(lbl, TR(L"[%d files] %s...", L"[%d файл.] %s..."), count, name);

		RECT tr{ lx, rc.top + S(6), rc.right - S(84), rc.bottom - S(6) };
		DrawTextW(hdc, lbl, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
	} else {
		WCHAR line[148]{};
		int j = 0;
		BOOL sp = FALSE;
		for (DWORD i = 0; i < it->len && j < 140; ++i) {
			if (iswspace(it->text[i])) {
				if (!sp && j > 0) { line[j++] = L' '; sp = TRUE; }
			} else {
				line[j++] = it->text[i];
				sp = FALSE;
			}
		}
		if (it->len > 140) { lstrcpyW(line + j, L"..."); j += 3; }

		COLORREF swatch = 0;
		if (ReadColor(it->text, it->len, &swatch)) {
			int sz = S(14), sy = (rc.top + rc.bottom - sz) / 2;
			RECT sw{ lx, sy, lx + sz, sy + sz };
			HBRUSH cb = CreateSolidBrush(swatch);
			FillRect(hdc, &sw, cb);
			DeleteObject(cb);
			HPEN pen = CreatePen(PS_SOLID, 1, g.brd);
			HGDIOBJ oldP = SelectObject(hdc, pen), oldB = SelectObject(hdc, GetStockObject(NULL_BRUSH));
			Rectangle(hdc, sw.left, sw.top, sw.right, sw.bottom);
			SelectObject(hdc, oldB);
			SelectObject(hdc, oldP);
			DeleteObject(pen);
			lx += sz + S(8);
		}
		RECT tr{ lx, rc.top + S(6), rc.right - S(84), rc.bottom - S(6) };
		DrawTextW(hdc, line, j, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
	}

	SelectObject(hdc, g.fontSm);
	SetTextColor(hdc, it->pinned ? g.acc : g.mut);
	ULONGLONG now = NowSec(), diff = now > it->ts ? now - it->ts : 0;
	WCHAR age[16]{}, meta[40]{};
	if (diff < 60) lstrcpyW(age, TR(L"now", L"сейчас"));
	else if (diff < 3600) swprintf_s(age, TR(L"%llum", L"%lluм"), diff / 60);
	else if (diff < 86400) swprintf_s(age, TR(L"%lluh", L"%lluч"), diff / 3600);
	else swprintf_s(age, TR(L"%llud", L"%lluд"), diff / 86400);
	swprintf_s(meta, it->pinned ? L"PIN  %s" : L"%s", age);

	RECT mr{ rc.right - S(80), rc.top + S(6), rc.right - S(10), rc.bottom - S(6) };
	DrawTextW(hdc, meta, -1, &mr, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
	SelectObject(hdc, oldF);
}

struct SbInfo {
	int ly, lh, vis, th, ty;
};
static BOOL g_sbDrag = FALSE;
static int g_sbOff = 0;

static BOOL GetSb(HWND hwnd, SbInfo* s) {
	RECT rc{};
	GetClientRect(hwnd, &rc);
	s->ly = S(PAD) + S(FIND_H) + S(8);
	s->lh = rc.bottom - s->ly - S(FOOT_H) - S(6);
	s->vis = s->lh / S(RowH());
	if (!g.list || s->vis <= 0 || g.nVis <= s->vis) return FALSE;
	int top = (int)SendMessageW(g.list, LB_GETTOPINDEX, 0, 0);
	s->th = (s->lh * s->vis) / g.nVis;
	if (s->th < S(18)) s->th = S(18);
	s->ty = s->ly + ((s->lh - s->th) * top) / (g.nVis - s->vis);
	return TRUE;
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
	switch (msg) {
	case WM_CREATE: {
		g.dpi = (int)GetDpiForWindow(hwnd);
		DWORD round = 2;
		DwmSetWindowAttribute(hwnd, 33, &round, sizeof(round));
		SetTheme();

		g.find = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
			0, 0, 100, 30, hwnd, (HMENU)IDC_FIND, NULL, NULL);
		g.oldFind = (WNDPROC)SetWindowLongPtrW(g.find, GWLP_WNDPROC, (LONG_PTR)EditProc);

		g.list = CreateWindowExW(0, L"LISTBOX", L"",
			WS_CHILD | WS_VISIBLE | LBS_OWNERDRAWFIXED | LBS_NOINTEGRALHEIGHT | LBS_NOTIFY,
			0, 0, 100, 100, hwnd, (HMENU)IDC_LIST, NULL, NULL);
		g.oldList = (WNDPROC)SetWindowLongPtrW(g.list, GWLP_WNDPROC, (LONG_PTR)ListProc);

		SetLang();
		ResizeUI();
		AddClipboardFormatListener(hwnd);
		SetHook();
		return 0;
	}
	case WM_DPICHANGED:
		g.dpi = HIWORD(wp);
		ResizeUI();
		if (lp) {
			const RECT* prc = (const RECT*)lp;
			SetWindowPos(hwnd, NULL, prc->left, prc->top, prc->right - prc->left, prc->bottom - prc->top, SWP_NOZORDER | SWP_NOACTIVATE);
		}
		return 0;
	case WM_SETTINGCHANGE:
		if (lp && lstrcmpW((LPCWSTR)lp, L"ImmersiveColorSet") == 0) {
			SetTheme();
			InvalidateRect(hwnd, NULL, TRUE);
		}
		return 0;
	case WM_CLIPBOARDUPDATE:
		g.clipRetry = 0;
		GrabClip();
		return 0;
	case WM_HOTKEY: if (wp == HK_ID) ShowWnd(); return 0;
	case WM_POPUP: ShowWnd(); return 0;
	case WM_TIMER:
		if (wp == TMR_FADE) {
			g.alpha += 40;
			if (g.alpha >= 255) { g.alpha = 255; KillTimer(hwnd, TMR_FADE); }
			SetLayeredWindowAttributes(hwnd, 0, (BYTE)g.alpha, LWA_ALPHA);
		} else if (wp == TMR_CLIP) {
			KillTimer(hwnd, TMR_CLIP);
			GrabClip();
		}
		return 0;
	case WM_ACTIVATE:
		if (LOWORD(wp) == WA_INACTIVE && !g.modal && IsWindowVisible(hwnd))
			HideWnd();
		return 0;
	case WM_COMMAND: {
		int id = LOWORD(wp);
		if (id == IDC_FIND && HIWORD(wp) == EN_CHANGE) {
			FillList();
		} else if (id == IDM_OPEN) {
			ShowWnd();
		} else if (id == IDM_PAUSE) {
			g.paused = !g.paused;
			SetHook();
		} else if (id == IDM_DEF) {
			g.defClip = !g.defClip;
			SaveDword(L"DefaultClipboard", g.defClip ? 1 : 0);
			SetHook();
		} else if (id == IDM_LANG_AUTO || id == IDM_LANG_EN || id == IDM_LANG_RU) {
			g.lang = id - IDM_LANG_AUTO;
			SaveDword(L"LangMode", (DWORD)g.lang);
			SetLang();
			SetHook();
			InvalidateRect(hwnd, NULL, TRUE);
		} else if (id == IDM_IGNORE) {
			WCHAR ipath[MAX_PATH]{};
			IgnPath(ipath, MAX_PATH);
			if (GetFileAttributesW(ipath) == INVALID_FILE_ATTRIBUTES) {
				HANDLE hf = CreateFileW(ipath, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
				if (hf != INVALID_HANDLE_VALUE) {
					static const char seed[] = "# One .exe name per line\r\nkeepass.exe\r\nkeepassxc.exe\r\nbitwarden.exe\r\n";
					DWORD wr = 0;
					WriteFile(hf, seed, (DWORD)(sizeof(seed) - 1), &wr, NULL);
					CloseHandle(hf);
				}
			}
			ShellExecuteW(NULL, L"open", ipath, NULL, NULL, SW_SHOWNORMAL);
		} else if (id == IDM_TTL_0 || id == IDM_TTL_7 || id == IDM_TTL_30) {
			g.ttl = (id == IDM_TTL_7) ? 7 : (id == IDM_TTL_30 ? 30 : 0);
			SaveDword(L"AutoClearDays", (DWORD)g.ttl);
			SortItems();
			HistorySave(g.path, &g.store);
			if (IsWindowVisible(hwnd)) FillList();
		} else if (id == IDM_CLEAR) {
			for (int i = g.store.n - 1; i >= 0; --i)
				if (!g.store.ptr[i].pinned) ListDel(&g.store, i);
			HistorySave(g.path, &g.store);
			if (IsWindowVisible(hwnd)) FillList();
		} else if (id == IDM_RUN) {
			HKEY key = NULL;
			if (RegOpenKeyExW(HKEY_CURRENT_USER, REG_RUN, 0, KEY_WRITE, &key) == ERROR_SUCCESS) {
				if (RegQueryValueExW(key, APP_TITLE, NULL, NULL, NULL, NULL) == ERROR_SUCCESS) {
					RegDeleteValueW(key, APP_TITLE);
				} else {
					WCHAR path[MAX_PATH]{}, val[MAX_PATH + 4]{};
					GetModuleFileNameW(NULL, path, MAX_PATH);
					swprintf_s(val, L"\"%s\"", path);
					RegSetValueExW(key, APP_TITLE, 0, REG_SZ, (const BYTE*)val, (DWORD)(lstrlenW(val) + 1) * sizeof(WCHAR));
				}
				RegCloseKey(key);
			}
		} else if (id == IDM_HK_CUSTOM && g.bind) {
			MONITORINFO mi{ sizeof(mi) };
			POINT pt{};
			GetCursorPos(&pt);
			GetMonitorInfoW(MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST), &mi);
			int hw = S(280), hh = S(64);
			SetWindowPos(g.bind, HWND_TOPMOST, (mi.rcWork.left + mi.rcWork.right - hw) / 2, (mi.rcWork.top + mi.rcWork.bottom - hh) / 2, hw, hh, SWP_SHOWWINDOW);
			SetForegroundWindow(g.bind);
		} else if (id >= IDM_HK_BASE && id < IDM_HK_BASE + (int)_countof(g_hk)) {
			int idx = id - IDM_HK_BASE;
			g.hkMod = g_hk[idx].mod;
			g.hkVk = g_hk[idx].vk;
			SaveDword(L"HotkeyMod", g.hkMod);
			SaveDword(L"HotkeyVk", g.hkVk);
			SetHook();
		} else if (id >= IDM_SZ_0 && id <= IDM_SZ_2) {
			g.wndSz = id - IDM_SZ_0;
			SaveDword(L"WndSize", (DWORD)g.wndSz);
			ResizeUI();
			if (IsWindowVisible(hwnd))
				SetWindowPos(hwnd, NULL, 0, 0, S(WndW()), S(WndH()), SWP_NOMOVE | SWP_NOZORDER);
			InvalidateRect(hwnd, NULL, TRUE);
		} else if (id >= IDM_FONT_0 && id <= IDM_FONT_2) {
			g.fontSz = id - IDM_FONT_0;
			SaveDword(L"FontSize", (DWORD)g.fontSz);
			ResizeUI();
			InvalidateRect(hwnd, NULL, TRUE);
		} else if (id == IDM_EXIT) {
			DestroyWindow(hwnd);
		}
		return 0;
	}
	case WM_DRAWITEM:
		if (wp == IDC_LIST) { DrawRow((const DRAWITEMSTRUCT*)lp); return TRUE; }
		break;
	case WM_MEASUREITEM:
		if (((MEASUREITEMSTRUCT*)lp)->CtlID == IDC_LIST) { ((MEASUREITEMSTRUCT*)lp)->itemHeight = S(RowH()); return TRUE; }
		break;
	case WM_CTLCOLOREDIT:
		SetTextColor((HDC)wp, g.txt);
		SetBkColor((HDC)wp, g.card);
		return (LRESULT)g.brCard;
	case WM_CTLCOLORLISTBOX:
		return (LRESULT)g.brBg;
	case WM_LBUTTONDOWN: {
		int x = (short)LOWORD(lp), y = (short)HIWORD(lp);
		RECT rc{};
		GetClientRect(hwnd, &rc);
		SbInfo s{};
		if (GetSb(hwnd, &s) && x >= rc.right - S(PAD) - S(8) && x <= rc.right - S(PAD) + S(4) && y >= s.ly && y < s.ly + s.lh) {
			g_sbDrag = TRUE;
			if (y >= s.ty && y < s.ty + s.th) {
				g_sbOff = y - s.ty;
			} else if (s.lh > s.th) {
				g_sbOff = s.th / 2;
				int ny = y - g_sbOff;
				if (ny < s.ly) ny = s.ly;
				if (ny > s.ly + s.lh - s.th) ny = s.ly + s.lh - s.th;
				int top = ((ny - s.ly) * (g.nVis - s.vis) + (s.lh - s.th) / 2) / (s.lh - s.th);
				SendMessageW(g.list, LB_SETTOPINDEX, top, 0);
				RECT sb{ rc.right - S(PAD) - S(6), s.ly, rc.right - S(PAD), s.ly + s.lh };
				InvalidateRect(hwnd, &sb, FALSE);
			}
			SetCapture(hwnd);
			return 0;
		}
		break;
	}
	case WM_MOUSEMOVE:
		if (g_sbDrag) {
			SbInfo s{};
			if (GetSb(hwnd, &s) && s.lh > s.th) {
				int ny = (short)HIWORD(lp) - g_sbOff;
				if (ny < s.ly) ny = s.ly;
				if (ny > s.ly + s.lh - s.th) ny = s.ly + s.lh - s.th;
				int top = ((ny - s.ly) * (g.nVis - s.vis) + (s.lh - s.th) / 2) / (s.lh - s.th);
				SendMessageW(g.list, LB_SETTOPINDEX, top, 0);
				RECT rc{};
				GetClientRect(hwnd, &rc);
				RECT sb{ rc.right - S(PAD) - S(6), s.ly, rc.right - S(PAD), s.ly + s.lh };
				InvalidateRect(hwnd, &sb, FALSE);
			}
			return 0;
		}
		break;
	case WM_LBUTTONUP:
		if (g_sbDrag) {
			g_sbDrag = FALSE;
			ReleaseCapture();
			return 0;
		}
		break;
	case WM_PAINT: {
		PAINTSTRUCT ps{};
		HDC hdc = BeginPaint(hwnd, &ps);
		RECT rc{};
		GetClientRect(hwnd, &rc);
		FillRect(hdc, &rc, g.brBg);

		HPEN pen = CreatePen(PS_SOLID, 1, g.brd);
		HGDIOBJ oldP = SelectObject(hdc, pen), oldB = SelectObject(hdc, GetStockObject(NULL_BRUSH));
		Rectangle(hdc, 0, 0, rc.right, rc.bottom);
		RECT sr{ S(PAD), S(PAD), rc.right - S(PAD), S(PAD) + S(FIND_H) };
		FillRect(hdc, &sr, g.brCard);
		Rectangle(hdc, sr.left, sr.top, sr.right, sr.bottom);
		SelectObject(hdc, oldB);
		SelectObject(hdc, oldP);
		DeleteObject(pen);

		SetBkMode(hdc, TRANSPARENT);
		HGDIOBJ oldF = SelectObject(hdc, g.fontSm);
		SetTextColor(hdc, g.mut);
		RECT foot{ S(PAD), rc.bottom - S(FOOT_H) - S(2), rc.right - S(PAD), rc.bottom - S(2) };
		DrawTextW(hdc, TR(L"Click: paste  |  Space: quick look  |  RMB: menu  |  Ctrl+P: pin",
			L"Клик: вставить  |  Space: просмотр  |  ПКМ: меню  |  Ctrl+P: пин"), -1, &foot, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
		SelectObject(hdc, oldF);

		SbInfo s{};
		BOOL hasSb = GetSb(hwnd, &s);
		RECT trkBg{ rc.right - S(PAD) - S(4), s.ly, rc.right - S(PAD), s.ly + s.lh };
		FillRect(hdc, &trkBg, g.brBg);
		if (hasSb) {
			RECT trk{ rc.right - S(PAD) - S(3), s.ty, rc.right - S(PAD), s.ty + s.th };
			HBRUSH tb = CreateSolidBrush(g.brd);
			FillRect(hdc, &trk, tb);
			DeleteObject(tb);
		}
		EndPaint(hwnd, &ps);
		return 0;
	}
	case WM_TRAY:
		if (lp == WM_LBUTTONUP || lp == WM_LBUTTONDBLCLK) {
			ShowWnd();
		} else if (lp == WM_RBUTTONUP) {
			POINT pt{};
			GetCursorPos(&pt);
			SetTheme();

			g_nPm = 0;
			int hkMenu = PmNew();
			BOOL matched = FALSE;
			for (int i = 0; i < (int)_countof(g_hk); ++i) {
				BOOL eq = !g.defClip && g.hkMod == g_hk[i].mod && g.hkVk == g_hk[i].vk;
				if (eq) matched = TRUE;
				PmAdd(hkMenu, IDM_HK_BASE + i, g_hk[i].text, eq);
			}
			PmSep(hkMenu);
			PmAdd(hkMenu, IDM_HK_CUSTOM, TR(L"Custom...", L"Свой..."), !g.defClip && !matched);

			int ttlMenu = PmNew();
			PmAdd(ttlMenu, IDM_TTL_0, TR(L"Never", L"Никогда"), g.ttl == 0);
			PmAdd(ttlMenu, IDM_TTL_7, TR(L"7 days", L"7 дней"), g.ttl == 7);
			PmAdd(ttlMenu, IDM_TTL_30, TR(L"30 days", L"30 дней"), g.ttl == 30);

			int langMenu = PmNew();
			PmAdd(langMenu, IDM_LANG_AUTO, TR(L"Auto", L"Авто"), g.lang == 0);
			PmAdd(langMenu, IDM_LANG_EN, L"English", g.lang == 1);
			PmAdd(langMenu, IDM_LANG_RU, L"Русский", g.lang == 2);

			int szMenu = PmNew();
			PmAdd(szMenu, IDM_SZ_0, TR(L"Compact", L"Компактное"), g.wndSz == 0);
			PmAdd(szMenu, IDM_SZ_1, TR(L"Normal", L"Обычное"), g.wndSz == 1);
			PmAdd(szMenu, IDM_SZ_2, TR(L"Wide", L"Широкое"), g.wndSz == 2);

			int fontMenu = PmNew();
			PmAdd(fontMenu, IDM_FONT_0, TR(L"Small", L"Мелкий"), g.fontSz == 0);
			PmAdd(fontMenu, IDM_FONT_1, TR(L"Medium", L"Средний"), g.fontSz == 1);
			PmAdd(fontMenu, IDM_FONT_2, TR(L"Large", L"Крупный"), g.fontSz == 2);

			BOOL startup = FALSE;
			HKEY rkey = NULL;
			if (RegOpenKeyExW(HKEY_CURRENT_USER, REG_RUN, 0, KEY_READ, &rkey) == ERROR_SUCCESS) {
				startup = RegQueryValueExW(rkey, APP_TITLE, NULL, NULL, NULL, NULL) == ERROR_SUCCESS;
				RegCloseKey(rkey);
			}

			WCHAR hkLbl[64]{}, openLbl[80]{};
			if (g.defClip) lstrcpyW(hkLbl, L"Win+V");
			else KeyStr(g.hkMod, g.hkVk, hkLbl, 64);
			swprintf_s(openLbl, TR(L"Open (%s)", L"Открыть (%s)"), hkLbl);

			int menu = PmNew();
			PmAdd(menu, IDM_OPEN, openLbl);
			PmAdd(menu, 0, TR(L"Hotkey", L"Хоткей"), FALSE, hkMenu);
			PmAdd(menu, IDM_DEF, TR(L"Use as default clipboard (Win+V)", L"Буфер по умолчанию (Win+V)"), g.defClip);
			PmAdd(menu, IDM_PAUSE, TR(L"Pause capture", L"Пауза захвата"), g.paused);
			PmAdd(menu, IDM_IGNORE, TR(L"Ignore list...", L"Игнор-лист..."));
			PmAdd(menu, 0, TR(L"Auto-clear", L"Автоочистка"), FALSE, ttlMenu);
			PmAdd(menu, 0, TR(L"Language", L"Язык"), FALSE, langMenu);
			PmAdd(menu, 0, TR(L"Window size", L"Размер окна"), FALSE, szMenu);
			PmAdd(menu, 0, TR(L"Font", L"Шрифт"), FALSE, fontMenu);
			PmAdd(menu, IDM_CLEAR, TR(L"Clear unpinned", L"Очистить незакреплённые"));
			PmAdd(menu, IDM_RUN, TR(L"Start with Windows", L"Автозапуск с Windows"), startup);
			PmSep(menu);
			PmAdd(menu, IDM_EXIT, TR(L"Exit", L"Выход"));

			SetForegroundWindow(hwnd);
			int cmd = RunMenu(menu, pt.x, pt.y, hwnd);
			if (cmd) PostMessageW(hwnd, WM_COMMAND, (WPARAM)cmd, 0);
		}
		return 0;
	case WM_DESTROY:
		if (g.hook) { UnhookWindowsHookEx(g.hook); g.hook = NULL; }
		RemoveClipboardFormatListener(hwnd);
		UnregisterHotKey(hwnd, HK_ID);
		Shell_NotifyIconW(NIM_DELETE, &g.nid);
		ListFree(&g.store);
		if (g.brBg) DeleteObject(g.brBg);
		if (g.brCard) DeleteObject(g.brCard);
		if (g.font) DeleteObject(g.font);
		if (g.fontSm) DeleteObject(g.fontSm);
		if (g.ico) DestroyIcon(g.ico);
		PostQuitMessage(0);
		return 0;
	}
	return DefWindowProcW(hwnd, msg, wp, lp);
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int) {
	SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

	HANDLE mutex = CreateMutexW(NULL, TRUE, L"Local\\clipboard-instance");
	if (GetLastError() == ERROR_ALREADY_EXISTS) {
		if (mutex) CloseHandle(mutex);
		return 0;
	}

	Gdiplus::GdiplusStartupInput gdipIn;
	ULONG_PTR gdipToken = 0;
	Gdiplus::GdiplusStartup(&gdipToken, &gdipIn, NULL);

	INITCOMMONCONTROLSEX icc{ sizeof(icc), ICC_STANDARD_CLASSES };
	InitCommonControlsEx(&icc);

	g.dpi = 96;
	g.hkMod = MOD_CONTROL | MOD_SHIFT;
	g.hkVk = 'V';
	g.wndSz = 1;
	g.fontSz = 1;
	g.alpha = 255;
	g.cfSkip = RegisterClipboardFormatW(L"ExcludeClipboardContentFromMonitorProcessing");
	g.cfStore = RegisterClipboardFormatW(L"CanIncludeInClipboardHistory");

	HKEY key = NULL;
	if (RegOpenKeyExW(HKEY_CURRENT_USER, REG_CFG, 0, KEY_READ, &key) == ERROR_SUCCESS) {
		DWORD val = 0, sz = sizeof(val);
		if (RegQueryValueExW(key, L"HotkeyMod", NULL, NULL, (BYTE*)&val, &sz) == ERROR_SUCCESS && val) g.hkMod = val;
		sz = sizeof(val);
		if (RegQueryValueExW(key, L"HotkeyVk", NULL, NULL, (BYTE*)&val, &sz) == ERROR_SUCCESS && val) g.hkVk = val;
		sz = sizeof(val);
		if (RegQueryValueExW(key, L"DefaultClipboard", NULL, NULL, (BYTE*)&val, &sz) == ERROR_SUCCESS) g.defClip = val != 0;
		sz = sizeof(val);
		if (RegQueryValueExW(key, L"AutoClearDays", NULL, NULL, (BYTE*)&val, &sz) == ERROR_SUCCESS) g.ttl = (int)val;
		sz = sizeof(val);
		if (RegQueryValueExW(key, L"LangMode", NULL, NULL, (BYTE*)&val, &sz) == ERROR_SUCCESS && val <= 2) g.lang = (int)val;
		sz = sizeof(val);
		if (RegQueryValueExW(key, L"WndSize", NULL, NULL, (BYTE*)&val, &sz) == ERROR_SUCCESS && val <= 2) g.wndSz = (int)val;
		sz = sizeof(val);
		if (RegQueryValueExW(key, L"FontSize", NULL, NULL, (BYTE*)&val, &sz) == ERROR_SUCCESS && val <= 2) g.fontSz = (int)val;
		RegCloseKey(key);
	}

	SetLang();
	HistoryPath(g.path, MAX_PATH);
	HistoryLoad(g.path, &g.store);
	SortItems();
	g.ico = LoadIconW(hInst, MAKEINTRESOURCEW(IDI_APP));

	WNDCLASSEXW wc{ sizeof(wc) };
	wc.lpfnWndProc = WndProc;
	wc.hInstance = hInst;
	wc.hIcon = g.ico;
	wc.hIconSm = g.ico;
	wc.lpszClassName = L"ClipWnd";
	wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
	RegisterClassExW(&wc);

	WNDCLASSEXW qlWc{ sizeof(qlWc) };
	qlWc.lpfnWndProc = PreviewProc;
	qlWc.hInstance = hInst;
	qlWc.lpszClassName = L"ClipPreview";
	RegisterClassExW(&qlWc);

	WNDCLASSEXW hkWc{ sizeof(hkWc) };
	hkWc.lpfnWndProc = BindProc;
	hkWc.hInstance = hInst;
	hkWc.lpszClassName = L"ClipBind";
	RegisterClassExW(&hkWc);

	WNDCLASSEXW mnWc{ sizeof(mnWc) };
	mnWc.lpfnWndProc = MenuProc;
	mnWc.hInstance = hInst;
	mnWc.hCursor = LoadCursorW(NULL, IDC_ARROW);
	mnWc.lpszClassName = L"ClipMenu";
	RegisterClassExW(&mnWc);

	g.nid.cbSize = sizeof(g.nid);
	g.nid.uID = TRAY_ID;
	g.nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
	g.nid.uCallbackMessage = WM_TRAY;
	g.nid.hIcon = g.ico;

	g.wnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_LAYERED, wc.lpszClassName, APP_TITLE,
		WS_POPUP, 0, 0, WndW(), WndH(), NULL, NULL, hInst, NULL);
	if (!g.wnd) {
		Gdiplus::GdiplusShutdown(gdipToken);
		if (mutex) CloseHandle(mutex);
		return 1;
	}
	SetLayeredWindowAttributes(g.wnd, 0, 255, LWA_ALPHA);
	g.nid.hWnd = g.wnd;
	Shell_NotifyIconW(NIM_ADD, &g.nid);
	SetHook();

	g.ql = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, qlWc.lpszClassName, L"",
		WS_POPUP, 0, 0, 340, 260, NULL, NULL, hInst, NULL);
	g.bind = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, hkWc.lpszClassName, L"",
		WS_POPUP, 0, 0, 280, 64, NULL, NULL, hInst, NULL);
	DWORD round = 2;
	if (g.ql)   DwmSetWindowAttribute(g.ql, 33, &round, sizeof(round));
	if (g.bind) DwmSetWindowAttribute(g.bind, 33, &round, sizeof(round));
	SetTheme();

	MSG msg{};
	while (GetMessageW(&msg, NULL, 0, 0) > 0) {
		TranslateMessage(&msg);
		DispatchMessageW(&msg);
	}

	Gdiplus::GdiplusShutdown(gdipToken);
	if (mutex) CloseHandle(mutex);
	return 0;
}
