#pragma once
// DirectWrite custom IDWriteFontCollectionLoader for loading private OTF/TTF fonts (Noto Sans CJK SC).
// Works on all Windows versions with standard <dwrite.h> (no GDI font limitation).
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <dwrite.h>
#include <atomic>
#include <string>
#include <vector>

namespace fontloader {

class FileEnumerator : public IDWriteFontFileEnumerator {
    std::atomic<ULONG> ref_{1};
    IDWriteFactory* factory_;
    std::vector<std::wstring> paths_;
    size_t idx_ = 0;
    IDWriteFontFile* cur_ = nullptr;

public:
    FileEnumerator(IDWriteFactory* f, std::vector<std::wstring> paths)
        : factory_(f), paths_(std::move(paths)) {}
    virtual ~FileEnumerator() { if (cur_) cur_->Release(); }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (riid == __uuidof(IUnknown) || riid == __uuidof(IDWriteFontFileEnumerator)) {
            *ppv = this; AddRef(); return S_OK;
        }
        *ppv = nullptr; return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++ref_; }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG r = --ref_; if (r == 0) delete this; return r;
    }
    HRESULT STDMETHODCALLTYPE MoveNext(BOOL* hasCurrentFile) override {
        if (cur_) { cur_->Release(); cur_ = nullptr; }
        while (idx_ < paths_.size()) {
            HRESULT hr = factory_->CreateFontFileReference(paths_[idx_++].c_str(), nullptr, &cur_);
            if (SUCCEEDED(hr) && cur_) { *hasCurrentFile = TRUE; return S_OK; }
        }
        *hasCurrentFile = FALSE;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetCurrentFontFile(IDWriteFontFile** fontFile) override {
        if (!cur_) return E_FAIL;
        cur_->AddRef();
        *fontFile = cur_;
        return S_OK;
    }
};

class CollectionLoader : public IDWriteFontCollectionLoader {
    std::atomic<ULONG> ref_{1};
    std::vector<std::wstring> paths_;

public:
    explicit CollectionLoader(std::vector<std::wstring> paths) : paths_(std::move(paths)) {}
    virtual ~CollectionLoader() = default;

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (riid == __uuidof(IUnknown) || riid == __uuidof(IDWriteFontCollectionLoader)) {
            *ppv = this; AddRef(); return S_OK;
        }
        *ppv = nullptr; return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++ref_; }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG r = --ref_; if (r == 0) delete this; return r;
    }
    HRESULT STDMETHODCALLTYPE CreateEnumeratorFromKey(
        IDWriteFactory* factory, void const*, UINT32, IDWriteFontFileEnumerator** enumerator) override {
        *enumerator = new FileEnumerator(factory, paths_);
        return S_OK;
    }
};

inline IDWriteFontCollection* load_noto_collection(IDWriteFactory* dw) {
    if (!dw) return nullptr;
    static const wchar_t* dirs[] = { L"fonts", L"C:\\Users\\haki0\\deskcal\\fonts" };
    static const wchar_t* files[] = { L"NotoSansCJKsc-Regular.otf", L"NotoSansCJKsc-Bold.otf" };
    std::vector<std::wstring> found;
    for (auto* d : dirs) {
        for (auto* f : files) {
            std::wstring p = std::wstring(d) + L"\\" + f;
            if (GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES) found.push_back(p);
        }
        if (!found.empty()) break;
    }
    if (found.empty()) return nullptr;
    static CollectionLoader* loader = nullptr;
    if (!loader) {
        loader = new CollectionLoader(found);
        dw->RegisterFontCollectionLoader(loader);
    }
    UINT32 key = 1;
    IDWriteFontCollection* col = nullptr;
    if (SUCCEEDED(dw->CreateCustomFontCollection(loader, &key, sizeof(key), &col))) return col;
    return nullptr;
}

} // namespace fontloader
