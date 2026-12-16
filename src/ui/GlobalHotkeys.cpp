#include "ui/GlobalHotkeys.h"
#include <array>

#if JUCE_MAC
 #include <Carbon/Carbon.h>
#elif JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
#endif

namespace voxrack {

bool GlobalHotkeys::valid (const juce::String& keys)
{
    if (keys.length() != count && keys.length() != pad1) return false;
    for (int i = 0; i < keys.length(); ++i)
        if (keys[i] != '-' && (! juce::String (alphabet).containsChar (keys[i]) || keys.indexOfChar (keys[i]) != i))
            return false;
    return true;
}

struct GlobalHotkeys::Native
{
    GlobalHotkeys& owner;
    explicit Native (GlobalHotkeys& target) : owner (target)
    {
       #if JUCE_MAC
        const EventTypeSpec events[] = { { kEventClassKeyboard, kEventHotKeyPressed },
                                         { kEventClassKeyboard, kEventHotKeyReleased } };
        InstallApplicationEventHandler (handle, 2, events, this, &handler);
       #elif JUCE_WINDOWS
        WNDCLASSW wc {};
        wc.lpfnWndProc = handle;
        wc.hInstance = GetModuleHandleW (nullptr);
        wc.lpszClassName = L"VoxRackGlobalHotkeys";
        if (RegisterClassW (&wc) || GetLastError() == ERROR_CLASS_ALREADY_EXISTS)
        {
            window = CreateWindowExW (0, wc.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE,
                                      nullptr, wc.hInstance, nullptr);
            if (window) SetWindowLongPtrW (window, GWLP_USERDATA, reinterpret_cast<LONG_PTR> (this));
        }
       #endif
    }
    ~Native()
    {
       #if JUCE_MAC
        for (auto ref : refs)
            if (ref) UnregisterEventHotKey (ref);
        if (handler) RemoveEventHandler (handler);
       #elif JUCE_WINDOWS
        if (window)
        {
            for (int i = 0; i < count; ++i) UnregisterHotKey (window, i + 1);
            DestroyWindow (window);
        }
       #endif
    }
    void trigger (int i)
    {
        if (i >= 0 && i < count && owner.onAction) owner.onAction (static_cast<Action> (i));
    }

   #if JUCE_MAC
    static constexpr UInt32 signature = 0x56525832;
    std::array<EventHotKeyRef, count> refs {};
    std::array<bool, count> down {};
    EventHandlerRef handler = nullptr;
    static OSStatus handle (EventHandlerCallRef, EventRef event, void* context)
    {
        EventHotKeyID key {};
        if (GetEventParameter (event, kEventParamDirectObject, typeEventHotKeyID, nullptr,
                               sizeof (key), nullptr, &key) != noErr || key.signature != signature || key.id >= count)
            return eventNotHandledErr;
        auto& self = *static_cast<Native*> (context);
        const bool pressed = GetEventKind (event) == kEventHotKeyPressed;
        const bool held = self.down[key.id];
        self.down[key.id] = pressed;
        if (pressed && ! held) self.trigger (static_cast<int> (key.id));
        return noErr;
    }
   #elif JUCE_WINDOWS
    HWND window = nullptr;
    static LRESULT CALLBACK handle (HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
    {
        if (msg == WM_HOTKEY)
        {
            if (auto* self = reinterpret_cast<Native*> (GetWindowLongPtrW (hwnd, GWLP_USERDATA)))
                self->trigger (static_cast<int> (wp) - 1);
            return 0;
        }
        return DefWindowProcW (hwnd, msg, wp, lp);
    }
   #endif

    bool bind (int i, juce::juce_wchar key)
    {
       #if JUCE_MAC
        constexpr UInt32 codes[] = {
            kVK_ANSI_A,kVK_ANSI_B,kVK_ANSI_C,kVK_ANSI_D,kVK_ANSI_E,kVK_ANSI_F,kVK_ANSI_G,
            kVK_ANSI_H,kVK_ANSI_I,kVK_ANSI_J,kVK_ANSI_K,kVK_ANSI_L,kVK_ANSI_M,kVK_ANSI_N,
            kVK_ANSI_O,kVK_ANSI_P,kVK_ANSI_Q,kVK_ANSI_R,kVK_ANSI_S,kVK_ANSI_T,kVK_ANSI_U,
            kVK_ANSI_V,kVK_ANSI_W,kVK_ANSI_X,kVK_ANSI_Y,kVK_ANSI_Z,kVK_ANSI_0,kVK_ANSI_1,
            kVK_ANSI_2,kVK_ANSI_3,kVK_ANSI_4,kVK_ANSI_5,kVK_ANSI_6,kVK_ANSI_7,kVK_ANSI_8,kVK_ANSI_9 };
        return handler && RegisterEventHotKey (codes[juce::String (alphabet).indexOfChar (key)],
            controlKey | optionKey | shiftKey, { signature, static_cast<UInt32> (i) },
            GetApplicationEventTarget(), 0, &refs[static_cast<size_t> (i)]) == noErr;
       #elif JUCE_WINDOWS
        return window && RegisterHotKey (window, i + 1, MOD_CONTROL | MOD_ALT | MOD_SHIFT | MOD_NOREPEAT,
                                         static_cast<UINT> (key)) != 0;
       #else
        juce::ignoreUnused (i, key);
        return false;
       #endif
    }
};

GlobalHotkeys::GlobalHotkeys() = default;
GlobalHotkeys::~GlobalHotkeys() = default;

bool GlobalHotkeys::configure (bool enable, const juce::String& keys)
{
    if (! valid (keys)) return false;
    native_.reset();
    enabled_ = enable;
    // Existing users must opt in to newly added global key combinations.
    bindings_ = keys.paddedRight ('-', count);
    conflicts_.clear();
    if (enabled_)
    {
        native_ = std::make_unique<Native> (*this);
        for (int i = 0; i < count; ++i)
            if (bindings_[i] != '-' && ! native_->bind (i, bindings_[i]))
                conflicts_ += juce::String::charToString (bindings_[i]) + " ";
    }
    return true;
}
}
