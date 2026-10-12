#pragma once
#include "common.h"
RECT PrimaryBounds();
bool PrimaryCovered(HWND wallpaper, HWND controller);
class DesktopHost {
public:
    bool AttachToDesktop(HINSTANCE instance);
    bool CreatePreview(HINSTANCE instance);
    bool Healthy() const;
    void Resize();
    void Show(bool visible);
    void Destroy();
    HWND Window() const { return window_; }
private:
    HWND window_{}, worker_{};
    bool preview_{};
};
