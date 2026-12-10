#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace sc::ui
{

/** Issue #188: JUCE's popup menus trigger an item when ANY mouse button is
    released over it and do not say which one. This remembers the app's last
    mouse press (a global mouse listener: menus are separate desktop windows),
    so a menu's handler can tell a right-click on an item (or Ctrl+click on
    macOS: `isPopupMenu()`) from a left one and show that item's own
    right-click menu instead of running it (File > Open Recent, File > Loaded
    Files). Message thread only. */
class MenuPressTracker : private juce::MouseListener
{
public:
    MenuPressTracker()  { juce::Desktop::getInstance().addGlobalMouseListener (this); }
    ~MenuPressTracker() override { juce::Desktop::getInstance().removeGlobalMouseListener (this); }

    /** True when the last press was a right-click that happened moments ago
        (the click that just triggered a menu item); a press longer ago (say, a
        right-click elsewhere before the menu was used from the keyboard) does
        not count. Clears it, so it is answered once. */
    bool takeRightClick()
    {
        const bool recent = juce::Time::getMillisecondCounter() - pressedAt_ <= kWindowMs;
        const bool r = popup_ && recent;
        popup_ = false;
        return r;
    }

    /** Records a press (what the global listener does; public for the tests). */
    void notePress (const juce::MouseEvent& e)
    {
        popup_ = e.mods.isPopupMenu();
        pressedAt_ = juce::Time::getMillisecondCounter();
    }

    static constexpr juce::uint32 kWindowMs = 3000;

private:
    void mouseDown (const juce::MouseEvent& e) override { notePress (e); }

    bool popup_ = false;
    juce::uint32 pressedAt_ = 0;

    JUCE_DECLARE_NON_COPYABLE (MenuPressTracker)
};

} // namespace sc::ui
