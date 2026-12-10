// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <QList>
#include <QRectF>
#include <QString>

#include <algorithm>
#include <functional>

namespace Kadunce
{

// Where Table's rows stand on its display: pills of workspaces under the top
// edge, the chosen one's cards hanging below it on a stem, the depth line
// between them, past which the cards are chosen, and the lift line under the
// cards, past which a card is moved. Both lines sit 5 mm from the row above them, for a finger.
// The effect measures text; this places everything, so hit tests and drawing
// agree.
struct TableTabContent {
    // Empty for a workspace nothing has named yet: its tab is its number.
    QString name;
    bool current = false;
    int colours = 0;
    // The desktop's place in KDE's order, from 1, which KDE's own
    // Switch to Desktop shortcuts use.
    int number = 0;
    // Being renamed: the name is what has been typed, shown whole however
    // crowded the row, with room for the cursor when nothing has.
    bool editing = false;
};

// What a crowded row gives up, in this order, so every workspace stays in
// reach: the names shorten, the application colours go,
// the names shorten further, and at their smallest the tabs are circles
// holding only their numbers.
enum class TableTabParts { All, NoColours, NamesOnly, Numbers };

// One card of a Stack, as it hangs under the Stack when the Stack is rested on.
struct TableMemberContent {
    QString application;
    QString title;
};

struct TableCardContent {
    QString application;
    QString title;
    // A stack's cards behind its face, whose edges show to its left.
    int stacked = 0;
    // A Stack's cards, front first, the face among them; empty for a card
    // standing alone.
    QList<TableMemberContent> members = {};
};

// What Table reads of a window to decide whether it hangs in a workspace's
// row. Table is the suite's pager, so a window its application or the person
// keeps out of the taskbar, the pager or the task switcher stays out of Table
// too, whether or not it is a card.
struct TableWindowTraits {
    bool normal = true;
    bool onAllDesktops = false;
    // A dialog that follows its application's card.
    bool dependent = false;
    bool skipSwitcher = false;
    bool skipTaskbar = false;
    bool skipPager = false;
};

[[nodiscard]] inline bool tableListsWindow(const TableWindowTraits &window)
{
    return window.normal && !window.onAllDesktops && !window.dependent
        && !window.skipSwitcher && !window.skipTaskbar && !window.skipPager;
}

struct TableLayout {
    double row = 44.0;
    double tabsTop = 0.0;
    double trayTop = 0.0;
    double stemHeight = 26.0;
    double depth = 0.0;
    double lift = 0.0;
    double cardHeight = 0.0;
    // The card a row wider than the display was slid to keep in view, and
    // which rows are wider than the display.
    int shownWorkspace = -1;
    int shownCard = -1;
    QList<bool> overflowing;
    // Whether choosing that card moves its row: a row wider than the display
    // slides to the card chosen in it.
    [[nodiscard]] bool slidesTo(int workspace, int card) const
    {
        return workspace >= 0 && workspace < overflowing.size() && overflowing[workspace]
            && (workspace != shownWorkspace || card != shownCard);
    }
    QList<QRectF> tabs;
    QList<double> nameWidths;
    TableTabParts parts = TableTabParts::All;
    // Empty when no more workspaces can be made.
    QRectF plus;
    // Beside a tab whose name has been cleared: removes the workspace.
    QRectF remove;
    // Each workspace's cards, laid out as they hang under its own tab.
    QList<QList<QRectF>> cards;
    QList<QList<double>> textWidths;
    // Where a workspace with no cards says so, under its tab.
    QList<QRectF> empty;
    // The cards that hang under +, laid out as a tab's, and what they say.
    QList<QRectF> plusCards;
    QList<double> plusTextWidths;
    QList<TableCardContent> plusContents;
    // Each Stack's cards, front first, laid out as they hang under it once
    // it is rested on, by workspace and card; empty for a lone card. They
    // stand on a row of their own under the cards, the line into them where
    // the lift line stands without them, and their own lift line under them.
    QList<QList<QList<QRectF>>> members;
    QList<QList<QList<double>>> memberTextWidths;
    double membersTop = 0.0;
    double membersLift = 0.0;
};

struct TableMetrics {
    // Returns the width text takes at a pixel size, medium weight or regular.
    std::function<double(const QString &, double, bool)> measure;
};

// The piece under the finger lifts a little, and never into a neighbour's
// gap: Itasca keeps 4 between pills, so the tabs stand 8 apart and the cards
// 12, and a lift grows each side by at most 4. The number sits at the centre
// of the pill's rounded end.
namespace TableSizes {
inline constexpr double TabGap = 8.0;
inline constexpr double RowSide = 12.0;
inline constexpr double TabPadLeft = 13.0;
inline constexpr double TabPadRight = 16.0;
inline constexpr double TabInnerGap = 8.0;
// The number's place.
inline constexpr double Number = 20.0;
inline constexpr double Colour = 10.0;
inline constexpr double ColourGap = 4.0;
inline constexpr double NameSize = 14.0;
inline constexpr double NameMinimum = 36.0;
// About nine letters: what the colours keep for a name.
inline constexpr double NameComfortable = 72.0;
inline constexpr double PlusPad = 14.0;
inline constexpr double PlusIcon = 18.0;
inline constexpr double PlusIconGap = 6.0;
inline constexpr double StemHeight = 38.0;
// About 5 mm on the tablet: 25 logical pixels at its scale of 1.75.
inline constexpr double LineGap = 25.0;
inline constexpr double CardGap = 12.0;
inline constexpr double CardPadLeft = 16.0;
inline constexpr double CardPadRight = 16.0;
inline constexpr double CardIcon = 24.0;
inline constexpr double CardInnerGap = 8.0;
inline constexpr double CardAppSize = 13.0;
inline constexpr double CardTitleSize = 12.0;
inline constexpr double CardTitleMaximum = 150.0;
// Spread's closed stack: at most three edges behind the face, a step apart.
inline constexpr double SliverStep = 7.0;
inline constexpr int SliversShown = 3;
inline constexpr double TrayEdge = 12.0;
}

inline double tableRowHeight(double height)
{
    return std::clamp(height * 0.085, 34.0, 46.0);
}

// A tab's width apart from its name.
inline double tableTabFrame(const TableTabContent &tab, TableTabParts parts)
{
    using namespace TableSizes;
    double width = TabPadLeft + Number + TabPadRight;
    if (parts == TableTabParts::All && tab.colours > 0 && !tab.editing)
        width += TabInnerGap + tab.colours * Colour + (tab.colours - 1) * ColourGap;
    if (!tab.name.isEmpty() || tab.editing) width += TabInnerGap;
    return width;
}

// The + tab is a circle, and says New beside its + while a card is carried to
// it. An empty label shows the + alone; without a + no more workspaces can be
// made. A remove label puts its pill after the tab being renamed.
inline TableLayout layoutTable(const QSizeF &display, const QList<TableTabContent> &tabs,
    const QList<QList<TableCardContent>> &cards, const QString &plusLabel,
    const QString &emptyLabel, const TableMetrics &metrics, bool withPlus = true,
    const QString &removeLabel = QString(), const QList<TableCardContent> &plusCards = {},
    int shownWorkspace = -1, int shownCard = -1)
{
    using namespace TableSizes;
    TableLayout layout;
    layout.shownWorkspace = shownWorkspace;
    layout.shownCard = shownCard;
    layout.row = tableRowHeight(display.height());
    layout.tabsTop = display.height() * 0.04;
    layout.stemHeight = StemHeight;
    layout.trayTop = layout.tabsTop + layout.row + StemHeight;
    layout.depth = layout.tabsTop + layout.row + LineGap;

    // Each tab at its natural width. When the row is wider than the display
    // the names give way evenly, never below a readable minimum; past that
    // the tabs give up their parts in TableTabParts' order.
    const double plusWidth = !withPlus ? 0.0
        : plusLabel.isEmpty() ? layout.row
        : std::max(layout.row, PlusPad + PlusIcon + PlusIconGap + metrics.measure(plusLabel, NameSize, true) + PlusPad);
    int editing = -1;
    for (int i = 0; i < tabs.size(); ++i)
        if (tabs[i].editing) editing = i;
    const double removeWidth = editing < 0 || removeLabel.isEmpty() ? 0.0
        : PlusPad + metrics.measure(removeLabel, NameSize, true) + PlusPad;
    const double available = display.width() - 2 * RowSide - plusWidth - TabGap * (tabs.size() - (withPlus ? 0 : 1))
        - (removeWidth > 0 ? removeWidth + TabGap : 0.0);
    QList<double> natural;
    for (const auto &tab : tabs) {
        const double measured = tab.name.isEmpty() ? 0.0 : metrics.measure(tab.name, NameSize, true);
        natural.append(tab.editing ? std::max(measured + 2.0, NameMinimum) : measured);
    }
    // A tab is never narrower than the circle it becomes at its smallest.
    const auto frameOf = [&](int i, TableTabParts parts) {
        const double frame = tableTabFrame(tabs[i], parts);
        return tabs[i].name.isEmpty() && !tabs[i].editing ? std::max(layout.row, frame) : frame;
    };
    // The tab being renamed keeps its whole name at every tier.
    const auto kept = [&](int i, double floor) { return tabs[i].editing ? natural[i] : std::min(natural[i], floor); };
    const auto fits = [&](TableTabParts parts) {
        const double floor = parts == TableTabParts::NamesOnly ? NameMinimum : NameComfortable;
        double width = 0.0;
        for (int i = 0; i < tabs.size(); ++i) width += frameOf(i, parts) + kept(i, floor);
        return width <= available;
    };
    layout.parts = TableTabParts::Numbers;
    for (TableTabParts parts : {TableTabParts::All, TableTabParts::NoColours, TableTabParts::NamesOnly}) {
        if (fits(parts)) {
            layout.parts = parts;
            break;
        }
    }
    QList<double> names;
    QList<double> frames;
    for (int i = 0; i < tabs.size(); ++i) {
        const bool numbers = layout.parts == TableTabParts::Numbers && !tabs[i].editing;
        names.append(numbers ? 0.0 : natural[i]);
        frames.append(numbers ? layout.row : frameOf(i, layout.parts == TableTabParts::Numbers ? TableTabParts::NamesOnly : layout.parts));
    }
    double total = 0.0;
    for (int i = 0; i < tabs.size(); ++i) total += names[i] + frames[i];
    if (total > available && layout.parts != TableTabParts::Numbers && !tabs.isEmpty()) {
        double frameTotal = 0.0;
        for (int i = 0; i < tabs.size(); ++i) frameTotal += frames[i] + (tabs[i].editing ? names[i] : 0.0);
        double overflow = total - frameTotal - std::max(0.0, available - frameTotal);
        // Shorten the longest names first, down to what they share evenly;
        // the one being typed is left whole.
        const double typed = editing >= 0 ? names[editing] : 0.0;
        if (editing >= 0) names[editing] = 0.0;
        QList<double> sorted = names;
        std::sort(sorted.begin(), sorted.end(), std::greater<>());
        double cap = sorted.first();
        for (int i = 0; i < sorted.size() && overflow > 0; ++i) {
            const double next = i + 1 < sorted.size() ? std::max(sorted[i + 1], NameMinimum) : NameMinimum;
            const double cut = std::min(overflow, std::max(0.0, cap - next) * (i + 1));
            cap -= cut / (i + 1);
            overflow -= cut;
        }
        for (double &name : names) name = std::min(name, std::max(cap, std::min(name, NameMinimum)));
        if (editing >= 0) names[editing] = typed;
    }
    double rowWidth = plusWidth + TabGap * (tabs.size() - (withPlus ? 0 : 1)) + (removeWidth > 0 ? removeWidth + TabGap : 0.0);
    for (int i = 0; i < tabs.size(); ++i) rowWidth += names[i] + frames[i];
    double x = std::max(RowSide, (display.width() - rowWidth) / 2.0);
    for (int i = 0; i < tabs.size(); ++i) {
        const QRectF rect(x, layout.tabsTop, names[i] + frames[i], layout.row);
        layout.tabs.append(rect);
        layout.nameWidths.append(names[i]);
        x = rect.right() + TabGap;
        if (i == editing && removeWidth > 0) {
            layout.remove = QRectF(x, layout.tabsTop, removeWidth, layout.row);
            x = layout.remove.right() + TabGap;
        }
    }
    if (withPlus) layout.plus = QRectF(x, layout.tabsTop, plusWidth, layout.row);

    const double cardHeight = layout.row + 14.0;
    layout.cardHeight = cardHeight;
    layout.lift = layout.trayTop + cardHeight + LineGap;
    // A Stack's cards hang as the cards hang under a tab: their row stands as
    // far under its line as the cards stand under theirs.
    layout.membersTop = layout.lift + (StemHeight - LineGap);
    layout.membersLift = layout.membersTop + cardHeight + LineGap;
    // A row of cards hanging centred under a tab's centre, kept on the display.
    // A row wider than the display shortens the window titles, never below
    // the application's name; still too wide, every card is its icon alone,
    // as no name is ever cut. Wider still, it starts at the display's left
    // and slides to keep the card `shown` in view.
    const auto hang = [&](const QList<TableCardContent> &own, double centre, QList<QRectF> &rects, QList<double> &texts,
                          double top, int shown) {
        QList<double> frames;
        QList<double> words;
        QList<double> names;
        for (const auto &card : own) {
            names.append(metrics.measure(card.application, CardAppSize, true));
            words.append(std::max(names.last(), std::min(metrics.measure(card.title, CardTitleSize, false), CardTitleMaximum)));
            frames.append(CardPadLeft + CardIcon + CardInnerGap + CardPadRight
                + std::min(card.stacked, SliversShown) * SliverStep);
        }
        if (own.isEmpty()) return;
        const double room = display.width() - 2 * TrayEdge;
        double frameTotal = CardGap * (own.size() - 1);
        double wordTotal = 0.0;
        double nameTotal = 0.0;
        for (int i = 0; i < own.size(); ++i) {
            frameTotal += frames[i];
            wordTotal += words[i];
            nameTotal += names[i];
        }
        if (frameTotal + nameTotal > room) {
            for (int i = 0; i < own.size(); ++i) {
                words[i] = 0.0;
                frames[i] -= CardInnerGap;
            }
        } else if (frameTotal + wordTotal > room) {
            // The titles shorten evenly, the longest first, each to no less
            // than its application's name.
            double low = 0.0;
            double high = *std::max_element(words.cbegin(), words.cend());
            for (int step = 0; step < 40; ++step) {
                const double cap = (low + high) / 2.0;
                double total = frameTotal;
                for (int i = 0; i < own.size(); ++i) total += std::max(names[i], std::min(words[i], cap));
                (total > room ? high : low) = cap;
            }
            for (int i = 0; i < own.size(); ++i) words[i] = std::max(names[i], std::min(words[i], low));
        }
        QList<double> widths;
        double trayWidth = -CardGap;
        for (int i = 0; i < own.size(); ++i) {
            widths.append(frames[i] + words[i]);
            texts.append(words[i]);
            trayWidth += widths.last() + CardGap;
        }
        double left = std::clamp(centre - trayWidth / 2.0, TrayEdge,
            std::max(TrayEdge, display.width() - trayWidth - TrayEdge));
        if (trayWidth > room && shown >= 0 && shown < widths.size()) {
            double right = left - CardGap;
            for (int i = 0; i <= shown; ++i) right += widths[i] + CardGap;
            left -= std::max(0.0, right - (display.width() - TrayEdge));
        }
        for (double width : widths) {
            rects.append(QRectF(left, top, width, cardHeight));
            left += width + CardGap;
        }
    };
    for (int w = 0; w < tabs.size(); ++w) {
        const double centre = layout.tabs[w].center().x();
        QList<QRectF> rects;
        QList<double> texts;
        const QList<TableCardContent> own = w < cards.size() ? cards[w] : QList<TableCardContent>{};
        hang(own, centre, rects, texts, layout.trayTop, w == shownWorkspace ? shownCard : -1);
        // Each Stack's cards, centred under the Stack, kept on the display.
        QList<QList<QRectF>> memberRects;
        QList<QList<double>> memberTexts;
        for (int c = 0; c < own.size() && c < rects.size(); ++c) {
            QList<TableCardContent> hung;
            if (own[c].members.size() > 1)
                for (const auto &member : own[c].members) hung.append({member.application, member.title, 0});
            QList<QRectF> placed;
            QList<double> placedTexts;
            hang(hung, rects[c].center().x(), placed, placedTexts, layout.membersTop, -1);
            memberRects.append(placed);
            memberTexts.append(placedTexts);
        }
        layout.members.append(memberRects);
        layout.memberTextWidths.append(memberTexts);
        layout.overflowing.append(!rects.isEmpty()
            && rects.last().right() - rects.first().left() > display.width() - 2 * TrayEdge + 0.5);
        layout.cards.append(rects);
        layout.textWidths.append(texts);
        const double emptyWidth = metrics.measure(emptyLabel, CardTitleSize, false) + 28.0;
        layout.empty.append(QRectF(std::clamp(centre - emptyWidth / 2.0, TrayEdge,
            std::max(TrayEdge, display.width() - emptyWidth - TrayEdge)), layout.trayTop, emptyWidth, layout.row));
    }
    if (withPlus) {
        hang(plusCards, layout.plus.center().x(), layout.plusCards, layout.plusTextWidths, layout.trayTop, -1);
        layout.plusContents = plusCards;
    }
    return layout;
}

} // namespace Kadunce
