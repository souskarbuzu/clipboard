#pragma once
#include <windows.h>

struct ClipItem {
	BOOL is_img;
	BOOL is_file;
	BOOL pinned;
	ULONGLONG ts;
	ULONGLONG hash;
	WCHAR* text;
	DWORD len;
	BYTE* dib;
	DWORD dib_sz;
	int w;
	int h;
};

struct ClipList {
	ClipItem* ptr;
	int n;
	int cap;
};

void ItemFree(ClipItem* it);
void ListFree(ClipList* list);
BOOL ListPush(ClipList* list, const ClipItem* it);
void ListDel(ClipList* list, int idx);

void HistoryPath(WCHAR* out, DWORD cch);
void HistoryLoad(LPCWSTR path, ClipList* list);
BOOL HistorySave(LPCWSTR path, const ClipList* list);
