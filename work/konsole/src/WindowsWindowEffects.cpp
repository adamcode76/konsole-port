/*
    SPDX-FileCopyrightText: 2026 Konsole Windows port contributors
    SPDX-License-Identifier: GPL-2.0-or-later
*/

#include "WindowsWindowEffects.h"

#include <QEvent>
#include <QTimer>
#include <QWidget>
#include <QWindow>
#include <qt_windows.h>

#include <dwmapi.h>
#include <dcomp.h>
#include <wrl/client.h>
#include <bit>
#include <vector>

#include <konsoledebug.h>

namespace
{
// DWMWA_REDIRECTIONBITMAP_ALPHA was added in Windows 11 build 26100.
// Older versions of the Windows SDK and MinGW omit this enum member.
constexpr DWORD redirectionBitmapAlpha = 39;

bool enablePerPixelAlpha(HWND hwnd)
{
    if (GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_LAYERED) {
        // In frameless mode Qt already uses UpdateLayeredWindowIndirect.
        return true;
    }
    const BOOL enabled = TRUE;
    if (SUCCEEDED(DwmSetWindowAttribute(hwnd, redirectionBitmapAlpha, &enabled, sizeof(enabled)))) {
        return true;
    }

    // Earlier DWM versions honor a premultiplied alpha channel when blur
    // behind is enabled. An off-client region avoids adding a color tint.
    // The actual blur effect is selected separately below.
    DWM_BLURBEHIND bb{};
    bb.dwFlags = DWM_BB_ENABLE | DWM_BB_BLURREGION;
    bb.fEnable = TRUE;
    bb.hRgnBlur = CreateRectRgn(0, 0, -1, -1);
    if (!bb.hRgnBlur) {
        return false;
    }
    const HRESULT result = DwmEnableBlurBehindWindow(hwnd, &bb);
    DeleteObject(bb.hRgnBlur);
    return SUCCEEDED(result);
}

bool isOverlaySurface(HWND window, LONG_PTR style)
{
    // NVIDIA's inactive overlay spans the monitor. It is transparent on
    // screen, but DWM returns opaque black for its layered thumbnail.
    constexpr LONG_PTR overlay = WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW;
    if ((style & overlay) != overlay || !(style & (WS_EX_LAYERED | WS_EX_NOREDIRECTIONBITMAP))) {
        return false;
    }
    wchar_t name[64]{};
    return GetClassNameW(window, name, 64) && lstrcmpW(name, L"CEF-OSC-WIDGET") == 0;
}
}

namespace Konsole
{
using Microsoft::WRL::ComPtr;

// Qt paints its premultiplied raster surface over a non-topmost composition
// target. DWM supplies live visuals. Pixel data never enters this process.
struct WindowsWindowEffects::Backdrop {
    // Optional DWM shared-thumbnail entry point. The documented thumbnail
    // API alone cannot attach a DirectComposition filter to the visual.
    using CreateVisual = HRESULT(WINAPI *)(HWND, HWND, DWORD, DWM_THUMBNAIL_PROPERTIES *, IUnknown *, void **, HTHUMBNAIL *);
    CreateVisual make = nullptr;
    HWND host = nullptr;
    HWND underlay = nullptr;
    static constexpr auto marker = L"Konsole.DirectComposition.Backdrop";
    ComPtr<IDCompositionDesktopDevice> device;
    ComPtr<IUnknown> identity;
    ComPtr<IDCompositionTarget> target;
    ComPtr<IDCompositionVisual2> root;
    ComPtr<IDCompositionVisual2> stack;
    ComPtr<IDCompositionGaussianBlurEffect> filter;
    struct Layer {
        HWND window = nullptr;
        RECT rect{};
        HTHUMBNAIL handle = nullptr;
        ComPtr<IDCompositionVisual> thumbnail;
        ComPtr<IDCompositionVisual2> placement;
        ~Layer()
        {
            if (handle) {
                DwmUnregisterThumbnail(handle);
            }
        }
    };
    std::vector<std::unique_ptr<Layer>> layers;
    RECT viewport{};
    UINT dpi = 0;
    ~Backdrop()
    {
        if (underlay) {
            ShowWindow(underlay, SW_HIDE);
        }
        if (target) {
            target->SetRoot(nullptr);
        }
        if (stack) {
            stack->RemoveAllVisuals();
        }
        layers.clear();
        if (device) {
            device->Commit();
        }
        target.Reset();
        if (underlay) {
            RemovePropW(underlay, marker);
            DestroyWindow(underlay);
        }
    }

    bool start(HWND window)
    {
        host = window;
        const auto dll = GetModuleHandleW(L"dwmapi.dll");
        if (!dll || (GetWindowLongPtrW(host, GWL_EXSTYLE) & WS_EX_LAYERED)) {
            return false;
        }
        make = std::bit_cast<CreateVisual>(GetProcAddress(dll, MAKEINTRESOURCEA(147)));
        // A composition target on the Qt HWND would cover the raster backing
        // store, even with topmost=FALSE. Keep the blur immediately below it.
        underlay = CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT,
                                   L"STATIC", L"", WS_POPUP | WS_DISABLED, 0, 0, 1, 1, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        if (!underlay || !SetPropW(underlay, marker, host)) {
            return false;
        }
        ComPtr<IDCompositionDevice3> effects;
        return make && SUCCEEDED(DCompositionCreateDevice3(nullptr, IID_PPV_ARGS(&device)))
            && SUCCEEDED(device.As(&identity)) && SUCCEEDED(device.As(&effects))
            && SUCCEEDED(device->CreateTargetForHwnd(underlay, FALSE, &target))
            && SUCCEEDED(device->CreateVisual(&root)) && SUCCEEDED(device->CreateVisual(&stack))
            && SUCCEEDED(effects->CreateGaussianBlurEffect(&filter))
            && SUCCEEDED(filter->SetBorderMode(D2D1_BORDER_MODE_HARD))
            && SUCCEEDED(root->AddVisual(stack.Get(), FALSE, nullptr))
            && SUCCEEDED(root->SetEffect(filter.Get())) && SUCCEEDED(target->SetRoot(root.Get()));
    }

    bool add(Layer &layer)
    {
        const auto &r = layer.rect;
        DWM_THUMBNAIL_PROPERTIES props{};
        props.dwFlags = DWM_TNP_VISIBLE | DWM_TNP_OPACITY | DWM_TNP_RECTDESTINATION | DWM_TNP_RECTSOURCE | DWM_TNP_SOURCECLIENTAREAONLY;
        props.fVisible = TRUE;
        props.opacity = 255;
        // The shared texture always has a local origin, even on a display
        // with negative coordinates. Place it in screen space separately.
        props.rcDestination = props.rcSource = {0, 0, r.right - r.left, r.bottom - r.top};
        if (FAILED(make(underlay, layer.window, 2, &props, identity.Get(), reinterpret_cast<void **>(layer.thumbnail.GetAddressOf()), &layer.handle))
            || !layer.thumbnail || FAILED(device->CreateVisual(&layer.placement))) {
            return false;
        }
        return SUCCEEDED(layer.placement->AddVisual(layer.thumbnail.Get(), FALSE, nullptr));
    }

    bool sync()
    {
        RECT view{};
        DWORD hidden = 0;
        if (!IsWindowVisible(host) || IsIconic(host) || !GetClientRect(host, &view) || IsRectEmpty(&view)
            || (SUCCEEDED(DwmGetWindowAttribute(host, DWMWA_CLOAKED, &hidden, sizeof(hidden))) && hidden)) {
            ShowWindow(underlay, SW_HIDE);
            return true;
        }
        MapWindowPoints(host, nullptr, reinterpret_cast<POINT *>(&view), 2);
        const UINT scale = GetDpiForWindow(host);
        const float sigma = 11.f * scale / 96.f;
        const int margin = static_cast<int>(3 * sigma + 1);
        RECT expanded = view;
        InflateRect(&expanded, margin, margin);
        const bool moved = !EqualRect(&viewport, &view);
        bool changed = moved || scale != dpi;
        if (changed) {
            const D2D_RECT_F clip{float(expanded.left), float(expanded.top), float(expanded.right), float(expanded.bottom)};
            if (FAILED(filter->SetStandardDeviation(sigma)) || FAILED(stack->SetClip(clip))
                || FAILED(root->SetOffsetX(-float(view.left))) || FAILED(root->SetOffsetY(-float(view.top)))) {
                return false;
            }
            dpi = scale;
            viewport = view;
        }

        // DWM animates the content itself. Only commit when window geometry,
        // visibility or stacking changes. Never include windows above us.
        size_t index = 0;
        HWND previous = host;
        for (int i = 0; i < 1024 && index < 24; ++i) {
            HWND w = GetWindow(previous, GW_HWNDNEXT);
            if (!w || w == host || w == previous) {
                break;
            }
            previous = w;
            RECT r{}, overlap{};
            DWORD cloaked = 0;
            if (w == underlay || !IsWindowVisible(w) || IsIconic(w) || !GetWindowRect(w, &r) || !IntersectRect(&overlap, &r, &expanded)
                || GetPropW(w, marker)
                || (SUCCEEDED(DwmGetWindowAttribute(w, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked)) {
                continue;
            }
            const auto style = GetWindowLongPtrW(w, GWL_EXSTYLE);
            if ((style & WS_EX_TRANSPARENT) || isOverlaySurface(w, style)) {
                continue;
            }
            DWORD affinity = 0;
            if (GetWindowDisplayAffinity(w, &affinity) && affinity != WDA_NONE) {
                break;
            }
            const bool reuse = index < layers.size() && layers[index]->window == w
                && layers[index]->rect.right - layers[index]->rect.left == r.right - r.left
                && layers[index]->rect.bottom - layers[index]->rect.top == r.bottom - r.top;
            if (!reuse) {
                while (layers.size() > index) {
                    stack->RemoveVisual(layers.back()->placement.Get());
                    layers.pop_back();
                    changed = true;
                }
                auto layer = std::make_unique<Layer>();
                layer->window = w;
                layer->rect = r;
                // Enumerating nearest first. An explicit sibling keeps
                // overlapping windows in their original desktop order.
                auto *above = layers.empty() ? nullptr : layers.back()->placement.Get();
                if (!add(*layer) || FAILED(stack->AddVisual(layer->placement.Get(), FALSE, above))) {
                    break;
                }
                layers.push_back(std::move(layer));
            }
            Layer &layer = *layers[index++];
            if (!reuse || !EqualRect(&layer.rect, &r)) {
                layer.rect = r;
                if (FAILED(layer.placement->SetOffsetX(float(r.left))) || FAILED(layer.placement->SetOffsetY(float(r.top)))) {
                    return false;
                }
                changed = true;
            }
            if (EqualRect(&overlap, &expanded) && !(style & WS_EX_LAYERED)) {
                break;
            }
        }
        while (layers.size() > index) {
            stack->RemoveVisual(layers.back()->placement.Get());
            layers.pop_back();
            changed = true;
        }
        if (changed && FAILED(device->Commit())) {
            return false;
        }
        if (layers.empty()) {
            ShowWindow(underlay, SW_HIDE);
        } else if (moved || !IsWindowVisible(underlay) || GetWindow(host, GW_HWNDNEXT) != underlay) {
            SetWindowPos(underlay, host, view.left, view.top, view.right - view.left, view.bottom - view.top,
                         SWP_NOACTIVATE | SWP_SHOWWINDOW | SWP_NOOWNERZORDER);
        }
        return true;
    }
};

WindowsWindowEffects::WindowsWindowEffects(QWidget *window)
    : QObject(window)
    , _timer(new QTimer(this))
    , _window(window)
{
    _timer->setInterval(100);
    connect(_timer, &QTimer::timeout, this, &WindowsWindowEffects::refresh);
    _window->installEventFilter(this);
}

WindowsWindowEffects::~WindowsWindowEffects() = default;

void WindowsWindowEffects::refresh()
{
    if (_backdrop && !_backdrop->sync()) {
        _timer->stop();
        _backdrop.reset();
        qCWarning(KonsoleDebug) << "DirectComposition failed, keeping transparent background";
    }
}

void WindowsWindowEffects::setBlur(bool blur)
{
    if (_blur != blur) {
        _blur = blur;
        apply();
    }
}

bool WindowsWindowEffects::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == _window) {
        switch (event->type()) {
        case QEvent::Hide:
            _timer->stop();
            _backdrop.reset();
            break;
        case QEvent::Move:
        case QEvent::Resize:
            refresh();
            break;
        case QEvent::Show:
        case QEvent::WinIdChange:
        case QEvent::ThemeChange:
        case QEvent::WindowStateChange:
            apply();
            break;
        default:
            break;
        }
    }
    return false;
}

void WindowsWindowEffects::apply()
{
    // Never call winId() while Qt is tearing down or replacing an HWND.
    const auto hwnd = reinterpret_cast<HWND>(_window->internalWinId());
    if (!_blur || !hwnd || !_window->isVisible() || _window->isMinimized() || (_backdrop && _backdrop->host != hwnd)) {
        _timer->stop();
        _backdrop.reset();
    }
    if (!hwnd || !_window->isVisible() || _window->isMinimized() || !_window->testAttribute(Qt::WA_TranslucentBackground)) {
        return;
    }
    if (!enablePerPixelAlpha(hwnd)) {
        qCWarning(KonsoleDebug) << "DWM could not enable per-pixel alpha";
        return;
    }

    // TerminalPainter writes only the background alpha to the Qt raster
    // backing store. Keep the foreground (and all chrome) at full opacity.
    const DWM_SYSTEMBACKDROP_TYPE backdrop = DWMSBT_NONE;
    DwmSetWindowAttribute(hwnd, DWMWA_SYSTEMBACKDROP_TYPE, &backdrop, sizeof(backdrop));
    if (_blur && !_backdrop) {
        auto candidate = std::make_unique<Backdrop>();
        if (candidate->start(hwnd) && candidate->sync()) {
            _backdrop = std::move(candidate);
            _timer->start();
        } else {
            qCWarning(KonsoleDebug) << "Blur unavailable, keeping transparent background";
        }
    }
}
}
