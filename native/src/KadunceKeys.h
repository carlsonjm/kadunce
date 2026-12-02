// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <QString>
#include <Qt>

namespace Kadunce {

// The keys Kadunce answers (INPUT.md, and its controls map). They sit on Meta,
// which applications leave to the system, so Ctrl stays with applications. The
// arrows say where: with Meta alone the focus goes there, and with Shift the
// window goes there. They are taken only while cards or a layout are shown,
// and the plain keys only while Spread is: anywhere else they stay KDE's or
// the application's.
enum class KeyAction {
    None,
    // Taken and doing nothing: KDE's own meaning would break the cards.
    Hold,
    Spread,
    Table,
    Previous,
    Next,
    StackPrevious,
    StackNext,
    Bento,
    ZoneMode,
    Release,
    Open,
    Back,
    FocusLeft,
    FocusRight,
    FocusUp,
    FocusDown,
    CarryLeft,
    CarryRight,
    // A pane's card goes one place deeper in its Stack, or, in none, joins
    // the Stack of the pane used just before it.
    Deeper,
    // Meta+Shift+Down on a pane: one standing alone steps down from its top
    // corner to its half to its bottom corner; one in a layout leaves it.
    LetGo,
    // Meta+Shift+U, beside Meta+Shift+S: a pane's card leaves its Stack; in
    // Spread, the centred card leaves its Stack as one pulled down does; the
    // Active card leaves the Stack it fronts.
    Unstack,
    DividerLeft,
    DividerRight,
    // The card in use, with its Stack, goes to the workspace before or after;
    // the person stays where they are, as KDE's own keys for a window do.
    WorkspaceLeft,
    WorkspaceRight,
    // Meta+Shift+Up: a pane becomes the card the display shows whole, its
    // layout held in Spread, one standing alone first stepping up through its
    // half and its top corner; Meta+Shift+Down puts it back in its place there.
    Fill,
    Unfill,
    // Meta+Shift+S, stacking's own key as on COSMIC: a pane, the centred card
    // of Spread or the Active card joins the Stack of the one used just
    // before it; pressed again, it goes one deeper.
    StackToggle,
    // Meta+Shift+PgDown and PgUp: the card in front of the focused Stack goes
    // one place back, or forward again.
    StackBack,
    StackForward,
    // Meta+Shift+Backspace: the focused card or pane goes back to the Plasma
    // desktop, as at the bottom edge.
    ToDesktop,
    // Delete in Spread: the centred card's app closes, as flicked up.
    CloseCard,
};

struct KeyContext {
    // Cards are on the tablet, as the Active card or in Spread.
    bool cardsShown = false;
    // Spread is shown and nothing else, such as the search launcher, has the
    // keys.
    bool spreadShown = false;
    // Table answers its key; a test can leave it out.
    bool table = false;
    // The focused window is a pane of a display's layout, outside Spread.
    bool pane = false;
    // The Active card stands alone on a display sized Connected, where it
    // moves as a pane does, or is a Solo display's with cards on every
    // display, where it goes on to the display beside.
    bool lone = false;
    // The Active card a display shows fronts a Stack.
    bool stacked = false;
    // A workspace lies to that side of the one shown.
    bool workspaceLeft = false, workspaceRight = false;
    // The focused window is one a stage holds, shown or not: KDE's keys
    // never carry such a window off its workspace with the person.
    bool held = false;
};

inline KeyAction keyActionFor(int key, Qt::KeyboardModifiers modifiers, const KeyContext &context)
{
    const Qt::KeyboardModifiers relevant = modifiers
        & (Qt::ShiftModifier | Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier);
    // Spread answers for the row it shows, whichever window has the focus.
    const bool pane = context.pane && !context.spreadShown;
    const bool stack = context.cardsShown || pane;
    const bool carry = pane || (context.lone && !context.spreadShown);
    if (relevant == Qt::MetaModifier) {
        switch (key) {
        case Qt::Key_S: return KeyAction::Spread;
        case Qt::Key_W: return context.table ? KeyAction::Table : KeyAction::None;
        case Qt::Key_B: return KeyAction::Bento;
        case Qt::Key_Left: return pane ? KeyAction::FocusLeft
            : context.cardsShown ? KeyAction::Previous : KeyAction::None;
        case Qt::Key_Right: return pane ? KeyAction::FocusRight
            : context.cardsShown ? KeyAction::Next : KeyAction::None;
        case Qt::Key_Up: return pane ? KeyAction::FocusUp
            : context.cardsShown ? KeyAction::Hold : KeyAction::None;
        case Qt::Key_Down: return pane ? KeyAction::FocusDown
            : context.cardsShown ? KeyAction::Hold : KeyAction::None;
        // A Stack is a ring, so Tab goes round it.
        case Qt::Key_Tab: return stack ? KeyAction::StackNext : KeyAction::None;
        // Shift, spent on making Tab into Backtab, may not be reported.
        case Qt::Key_Backtab: return stack ? KeyAction::StackPrevious : KeyAction::None;
        case Qt::Key_BracketLeft: return pane ? KeyAction::DividerLeft : KeyAction::None;
        case Qt::Key_BracketRight: return pane ? KeyAction::DividerRight : KeyAction::None;
        default: return KeyAction::None;
        }
    }
    if (relevant == (Qt::MetaModifier | Qt::ShiftModifier)) {
        switch (key) {
        // Monitors switch between filling themselves and the zones drawn there.
        case Qt::Key_B: return KeyAction::ZoneMode;
        case Qt::Key_Tab:
        case Qt::Key_Backtab: return stack ? KeyAction::StackPrevious : KeyAction::None;
        case Qt::Key_Left: return carry ? KeyAction::CarryLeft : KeyAction::None;
        case Qt::Key_Right: return carry ? KeyAction::CarryRight : KeyAction::None;
        // Up and Down change a card's size, as on most desktops.
        case Qt::Key_Up: return pane ? KeyAction::Fill : KeyAction::None;
        case Qt::Key_Down: return pane ? KeyAction::LetGo
            : (context.lone || context.stacked) && !context.spreadShown ? KeyAction::Unfill : KeyAction::None;
        case Qt::Key_U: return pane || context.cardsShown ? KeyAction::Unstack : KeyAction::None;
        case Qt::Key_S: return pane || context.cardsShown ? KeyAction::StackToggle : KeyAction::None;
        case Qt::Key_PageDown: return pane || context.cardsShown ? KeyAction::StackBack : KeyAction::None;
        case Qt::Key_PageUp: return pane || context.cardsShown ? KeyAction::StackForward : KeyAction::None;
        case Qt::Key_Backspace: return pane || (context.cardsShown && !context.spreadShown)
            ? KeyAction::ToDesktop : KeyAction::None;
        default: return KeyAction::None;
        }
    }
    if (relevant == (Qt::MetaModifier | Qt::ControlModifier | Qt::ShiftModifier)) {
        // KDE's Window One Desktop keys, taken while cards are shown so a
        // card's Stack goes with it, and on a pane when a workspace lies that
        // way, so the pane goes alone; anywhere else they stay KDE's.
        switch (key) {
        case Qt::Key_Left: return context.cardsShown || ((context.pane || context.held) && context.workspaceLeft)
            ? KeyAction::WorkspaceLeft : KeyAction::None;
        case Qt::Key_Right: return context.cardsShown || ((context.pane || context.held) && context.workspaceRight)
            ? KeyAction::WorkspaceRight : KeyAction::None;
        default: return KeyAction::None;
        }
    }
    if (relevant == Qt::NoModifier && context.spreadShown) {
        switch (key) {
        case Qt::Key_Left: return KeyAction::Previous;
        case Qt::Key_Right: return KeyAction::Next;
        case Qt::Key_Up: return KeyAction::StackPrevious;
        case Qt::Key_Down: return KeyAction::StackNext;
        case Qt::Key_Return:
        case Qt::Key_Enter: return KeyAction::Open;
        case Qt::Key_Escape: return KeyAction::Back;
        case Qt::Key_Delete: return KeyAction::CloseCard;
        default: return KeyAction::None;
        }
    }
    return KeyAction::None;
}

// In Spread, a key that types text without Ctrl, Alt or Meta held opens
// Search there with that text; Shift only chooses the character. Space alone
// and keys that type nothing, such as the arrows, Enter and Escape, keep their
// meaning. Once a search has begun, a space is part of it.
inline bool keyStartsSearch(const QString &text, Qt::KeyboardModifiers modifiers, bool begun = false)
{
    if (modifiers & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)) return false;
    if (text.isEmpty() || (!begun && text.trimmed().isEmpty())) return false;
    for (const QChar character : text)
        if (!character.isPrint()) return false;
    return true;
}

// Held down, moving the focus, along the row or round a Stack, a card deeper
// and a divider repeat; carrying a window and everything else happen once.
inline bool keyActionRepeats(KeyAction action)
{
    switch (action) {
    case KeyAction::Previous:
    case KeyAction::Next:
    case KeyAction::StackPrevious:
    case KeyAction::StackNext:
    case KeyAction::FocusLeft:
    case KeyAction::FocusRight:
    case KeyAction::FocusUp:
    case KeyAction::FocusDown:
    case KeyAction::Deeper:
    case KeyAction::DividerLeft:
    case KeyAction::DividerRight:
    case KeyAction::StackBack:
    case KeyAction::StackForward:
    case KeyAction::Hold: return true;
    default: return false;
    }
}

} // namespace Kadunce
