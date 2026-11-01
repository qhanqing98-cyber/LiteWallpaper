#include "policy.h"
#include <cmath>
#include <iostream>
int main() {
    int failures = 0;
    auto expect = [&](bool condition, const char* what) {
        if (!condition) { std::cerr << "FAIL " << what << '\n'; ++failures; }
    };
    PlaybackState s;
    expect(!ShouldPlay(s), "empty player stays idle");
    s.loaded = s.attached = true;
    expect(ShouldPlay(s), "ready visible desktop plays");
    for (auto member : {&PlaybackState::manualPause, &PlaybackState::locked, &PlaybackState::displayOff,
                       &PlaybackState::suspended, &PlaybackState::covered, &PlaybackState::failed}) {
        s.*member = true;
        expect(!ShouldPlay(s), "each pause reason stops playback");
        s.*member = false;
    }
    s.manualPause = s.locked = true;
    s.locked = false;
    expect(!ShouldPlay(s), "unlock cannot override manual pause");
    s.manualPause = false;
    s.attached = false;
    expect(!ShouldPlay(s), "lost desktop stops playback");
    s.attached = true;
    s.covered = true;
    expect(!ShouldPlay(s), "covered desktop pauses by default");
    expect(ShouldPlay(s, false), "turning off cover switch keeps video playing");
    s.manualPause = true;
    expect(!ShouldPlay(s, false), "cover switch never overrides manual pause");
    s.manualPause = false;
    s.locked = true;
    expect(!ShouldPlay(s, false), "cover switch never overrides screen lock");
    s.locked = false;
    s.displayOff = true;
    expect(!ShouldPlay(s, false), "cover switch never overrides display power off");
    auto equal = [](float a, float b) { return std::abs(a - b) < .0001f; };
    auto c = CenterCrop(16.0 / 9, 16.0 / 9);
    expect(equal(c.left, 0) && equal(c.bottom, 1), "matching aspect preserves full image");
    c = CenterCrop(32.0 / 9, 16.0 / 9);
    expect(equal(c.left, .25f) && equal(c.right, .75f) && equal(c.top, 0), "wide video crops both sides equally");
    c = CenterCrop(9.0 / 16, 16.0 / 9);
    expect(equal(c.left, 0) && equal(c.top + c.bottom, 1) && c.top > 0, "portrait video crops vertically");
    c = CenterCrop(0, 1);
    expect(equal(c.left, 0) && equal(c.bottom, 1), "invalid metadata avoids division by zero");
    if (!failures) std::cout << "PASS playback policy and center crop\n";
    return failures ? 1 : 0;
}
