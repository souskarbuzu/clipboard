#include "storage.h"
#include <shlobj.h>
#include <wincrypt.h>

#pragma comment(lib, "crypt32.lib")

#define HIST_MAGIC      0x504C4343
#define HIST_VER_PLAIN  1
#define HIST_VER_DPAPI  2
#define HIST_MAX_FILE   (256LL * 1024 * 1024)

void ItemFree(ClipItem* it) {
	HANDLE heap = GetProcessHeap();
	if (it->text) {
		HeapFree(heap, 0, it->text);
		it->text = NULL;
	}
	if (it->dib) {
		HeapFree(heap, 0, it->dib);
		it->dib = NULL;
	}
	it->len = 0;
	it->dib_sz = 0;
}

void ListFree(ClipList* list) {
	for (int i = 0; i < list->n; ++i)
		ItemFree(&list->ptr[i]);
	if (list->ptr) {
		HeapFree(GetProcessHeap(), 0, list->ptr);
		list->ptr = NULL;
	}
	list->n = 0;
	list->cap = 0;
}

BOOL ListPush(ClipList* list, const ClipItem* it) {
	if (list->n >= list->cap) {
		int cap = list->cap ? list->cap * 2 : 32;
		HANDLE heap = GetProcessHeap();
		ClipItem* p = list->ptr
			? (ClipItem*)HeapReAlloc(heap, 0, list->ptr, (SIZE_T)cap * sizeof(ClipItem))
			: (ClipItem*)HeapAlloc(heap, 0, (SIZE_T)cap * sizeof(ClipItem));
		if (!p) return FALSE;
		list->ptr = p;
		list->cap = cap;
	}
	list->ptr[list->n++] = *it;
	return TRUE;
}

void ListDel(ClipList* list, int idx) {
	if (idx < 0 || idx >= list->n) return;
	ItemFree(&list->ptr[idx]);
	if (idx < list->n - 1)
		MoveMemory(&list->ptr[idx], &list->ptr[idx + 1], (SIZE_T)(list->n - 1 - idx) * sizeof(ClipItem));
	--list->n;
}

void HistoryPath(WCHAR* out, DWORD cch) {
	PWSTR appdata = NULL;
	if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, NULL, &appdata)) && appdata) {
		lstrcpynW(out, appdata, cch);
		CoTaskMemFree(appdata);
	} else {
		lstrcpynW(out, L".", cch);
	}
	lstrcatW(out, L"\\clipboard");
	CreateDirectoryW(out, NULL);
	lstrcatW(out, L"\\history.dat");
}

static BOOL ReadBytes(const BYTE* buf, DWORD total, DWORD* pos, void* dst, DWORD len) {
	if (len > total - *pos) return FALSE;
	CopyMemory(dst, buf + *pos, len);
	*pos += len;
	return TRUE;
}

void HistoryLoad(LPCWSTR path, ClipList* list) {
	ListFree(list);

	HANDLE hf = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
	if (hf == INVALID_HANDLE_VALUE) return;

	LARGE_INTEGER fsz{};
	if (!GetFileSizeEx(hf, &fsz) || fsz.QuadPart < 12 || fsz.QuadPart > HIST_MAX_FILE) {
		CloseHandle(hf);
		return;
	}

	HANDLE heap = GetProcessHeap();
	BYTE* raw = (BYTE*)HeapAlloc(heap, 0, (SIZE_T)fsz.QuadPart);
	if (!raw) { CloseHandle(hf); return; }

	DWORD rd = 0;
	BOOL ok = ReadFile(hf, raw, (DWORD)fsz.QuadPart, &rd, NULL);
	CloseHandle(hf);
	if (!ok || rd < 12) { HeapFree(heap, 0, raw); return; }

	DWORD pos = 0, magic = 0, ver = 0;
	ReadBytes(raw, rd, &pos, &magic, 4);
	ReadBytes(raw, rd, &pos, &ver, 4);
	if (magic != HIST_MAGIC) { HeapFree(heap, 0, raw); return; }

	if (ver == HIST_VER_PLAIN) {
		DWORD cnt = 0;
		if (ReadBytes(raw, rd, &pos, &cnt, 4) && cnt <= 2000) {
			for (DWORD i = 0; i < cnt; ++i) {
				BYTE pin = 0;
				ULONGLONG ts = 0;
				DWORD len = 0;
				if (!ReadBytes(raw, rd, &pos, &pin, 1) || !ReadBytes(raw, rd, &pos, &ts, 8) ||
					!ReadBytes(raw, rd, &pos, &len, 4) || len > 1024 * 1024)
					break;
				ClipItem it{};
				it.pinned = pin != 0;
				it.ts = ts;
				it.len = len;
				it.text = (WCHAR*)HeapAlloc(heap, 0, (SIZE_T)(len + 1) * sizeof(WCHAR));
				if (!it.text) break;
				if (len > 0 && !ReadBytes(raw, rd, &pos, it.text, len * sizeof(WCHAR))) { ItemFree(&it); break; }
				it.text[len] = 0;
				ListPush(list, &it);
			}
		}
		HeapFree(heap, 0, raw);
		return;
	}

	if (ver != HIST_VER_DPAPI) { HeapFree(heap, 0, raw); return; }

	DWORD encSz = 0;
	if (!ReadBytes(raw, rd, &pos, &encSz, 4) || encSz == 0 || encSz > rd - pos) {
		HeapFree(heap, 0, raw);
		return;
	}

	DATA_BLOB in{ encSz, raw + pos }, out{};
	BOOL decOk = CryptUnprotectData(&in, NULL, NULL, NULL, NULL, CRYPTPROTECT_UI_FORBIDDEN, &out);
	HeapFree(heap, 0, raw);
	if (!decOk) return;

	DWORD dp = 0, cnt = 0;
	if (ReadBytes(out.pbData, out.cbData, &dp, &cnt, 4) && cnt <= 2000) {
		for (DWORD i = 0; i < cnt; ++i) {
			BYTE fl = 0;
			ULONGLONG ts = 0, hash = 0;
			int w = 0, h = 0;
			DWORD len = 0;
			if (!ReadBytes(out.pbData, out.cbData, &dp, &fl, 1) ||
				!ReadBytes(out.pbData, out.cbData, &dp, &ts, 8) ||
				!ReadBytes(out.pbData, out.cbData, &dp, &hash, 8) ||
				!ReadBytes(out.pbData, out.cbData, &dp, &w, 4) ||
				!ReadBytes(out.pbData, out.cbData, &dp, &h, 4) ||
				!ReadBytes(out.pbData, out.cbData, &dp, &len, 4))
				break;

			ClipItem it{};
			it.pinned = (fl & 1) != 0;
			it.is_img = (fl & 2) != 0;
			it.is_file = (fl & 4) != 0;
			it.ts = ts;
			it.hash = hash;
			it.w = w;
			it.h = h;

			if (it.is_img) {
				if (len > 32 * 1024 * 1024) break;
				it.dib_sz = len;
				if (len > 0) {
					it.dib = (BYTE*)HeapAlloc(heap, 0, len);
					if (!it.dib || !ReadBytes(out.pbData, out.cbData, &dp, it.dib, len)) { ItemFree(&it); break; }
				}
			} else {
				if (len > 1024 * 1024) break;
				it.len = len;
				it.text = (WCHAR*)HeapAlloc(heap, 0, (SIZE_T)(len + 1) * sizeof(WCHAR));
				if (!it.text) break;
				if (len > 0 && !ReadBytes(out.pbData, out.cbData, &dp, it.text, len * sizeof(WCHAR))) { ItemFree(&it); break; }
				it.text[len] = 0;
			}
			ListPush(list, &it);
		}
	}

	LocalFree(out.pbData);
}

BOOL HistorySave(LPCWSTR path, const ClipList* list) {
	SIZE_T total = 4;
	for (int i = 0; i < list->n; ++i) {
		const ClipItem* it = &list->ptr[i];
		total += 29 + (it->is_img ? it->dib_sz : it->len * sizeof(WCHAR));
	}

	HANDLE heap = GetProcessHeap();
	BYTE* plain = (BYTE*)HeapAlloc(heap, 0, total);
	if (!plain) return FALSE;

	DWORD pos = 0, cnt = (DWORD)list->n;
	CopyMemory(plain + pos, &cnt, 4); pos += 4;

	for (int i = 0; i < list->n; ++i) {
		const ClipItem* it = &list->ptr[i];
		BYTE fl = (it->pinned ? 1 : 0) | (it->is_img ? 2 : 0) | (it->is_file ? 4 : 0);
		DWORD len = it->is_img ? it->dib_sz : it->len;
		DWORD bytes = it->is_img ? len : len * sizeof(WCHAR);

		plain[pos++] = fl;
		CopyMemory(plain + pos, &it->ts, 8);   pos += 8;
		CopyMemory(plain + pos, &it->hash, 8); pos += 8;
		CopyMemory(plain + pos, &it->w, 4);    pos += 4;
		CopyMemory(plain + pos, &it->h, 4);    pos += 4;
		CopyMemory(plain + pos, &len, 4);      pos += 4;
		if (bytes > 0) {
			CopyMemory(plain + pos, it->is_img ? (const void*)it->dib : (const void*)it->text, bytes);
			pos += bytes;
		}
	}

	DATA_BLOB in{ pos, plain }, out{};
	BOOL encOk = CryptProtectData(&in, L"clipboard", NULL, NULL, NULL, CRYPTPROTECT_UI_FORBIDDEN, &out);
	HeapFree(heap, 0, plain);
	if (!encOk) return FALSE;

	HANDLE hf = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
	if (hf == INVALID_HANDLE_VALUE) { LocalFree(out.pbData); return FALSE; }

	DWORD hdr[3] = { HIST_MAGIC, HIST_VER_DPAPI, out.cbData }, wr = 0;
	BOOL ok = WriteFile(hf, hdr, sizeof(hdr), &wr, NULL) && WriteFile(hf, out.pbData, out.cbData, &wr, NULL);
	CloseHandle(hf);
	LocalFree(out.pbData);
	return ok;
}
