#pragma once
#include "platform.hpp"
#include <d2d1_1.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <dcomp.h>

namespace mini {
// A transparent DirectComposition surface lets Windows' acrylic remain visible.
// The fallback uses an opaque HWND surface when composition is unavailable.
class NativeSurface {
    HWND window=nullptr;
    Com<ID3D11Device> gpu;
    Com<IDXGIDevice> dxgi;
    Com<ID2D1Device> device;
    Com<ID2D1DeviceContext> context;
    Com<IDXGISwapChain1> swap;
    Com<IDCompositionDevice> composition;
    Com<IDCompositionTarget> destination;
    Com<IDCompositionVisual> visual;
    Com<ID2D1Bitmap1> bitmap;
    Com<ID2D1HwndRenderTarget> fallback;
    bool bind();
    bool transparentInput=false;
    bool lightTheme=true;
    bool commitPending=false;
    UINT pixelWidth=0,pixelHeight=0;
    bool extend_frame();
    void use_opaque_backdrop();
public:
    // The OS accepted the Acrylic request, not proof that blur is currently
    // active: Windows may substitute a solid material for power/accessibility.
    bool acrylic=false;
    void set_transparent_input(bool enabled);
    bool create(HWND hwnd,ID2D1Factory* factory,Com<ID2D1RenderTarget>& out,bool light=true);
    void set_theme(HWND hwnd,bool light);
    void reset();
    bool resize(UINT width,UINT height);
    void trim();
    HRESULT present();
};

// Popup surface with per-pixel alpha, including the shadow and rounded edges.
class LayeredSurface {
    HDC dc=nullptr;
    HBITMAP bitmap=nullptr;
    HGDIOBJ previous=nullptr;
    SIZE size{};
    Com<ID2D1DCRenderTarget> render;
public:
    ~LayeredSurface(){reset();}
    void reset();
    ID2D1RenderTarget* prepare(ID2D1Factory* factory,LONG width,LONG height);
    bool present(HWND hwnd) const;
};
}
