#pragma once

#include <functional>
#include <string>

#include "components/UiAppHost.h"
#include "components/lists/list.h"

class GfxRenderer;
class MappedInputManager;
namespace freeink {
struct Icon;
}

// FreeInkUI chrome for the toolbar reader menu (Settings -> Reader -> Reader
// Menu Style -> Toolbar), painted over the page that is already on screen:
//
//  - Toolbar: a bottom sheet holding a chapter scrub row (< capsule >) and a
//    Contents / Text / More tile row; the page above it stays untouched.
//  - Panel: a taller bottom sheet with a title, a paged row list (name left,
//    value right) and the same tile row as a switcher.
//  - Text panel: the same sheet holding a font-size stepper, a font button
//    and a grid of setting tiles (icon, name, current value) instead of a list.
//
// EpubReaderActivity owns the state (which overlay, selection, row contents)
// and the physical-button handling; this class owns the layout, the tap
// targets FreeInkUI registers for it, and the translation of dispatched
// actions back into the small event set the reader acts on. Nothing here
// clears the screen: the page stays visible around the chrome.
class ReaderToolbarUi : public UiAppHost {
 public:
  enum class Event {
    None = 0,
    Dismiss = 1,
    Tool = 2,
    PrevChapter = 3,
    NextChapter = 4,
    Scrub = 5,
    Row = 6,  // a list row, or a Text grid cell (value = TextCell) while the Text panel is open
  };

  // Text panel cells, in button-navigation order: the size stepper and font
  // button on top, then the setting tiles row by row.
  enum TextCell : int {
    TEXT_CELL_SIZE_DOWN = 0,
    TEXT_CELL_SIZE_UP,
    TEXT_CELL_FONT,
    TEXT_CELL_FIRST_TILE,
  };
  static constexpr int kMaxTextTiles = 12;

  struct TextTile {
    const freeink::Icon* icon = nullptr;
    const char* label = nullptr;
    const char* value = nullptr;
  };
  // Text the grid model points at. Owned here so it lives only while the
  // overlay is open; the reader assigns into it before each render.
  struct TextGridText {
    std::string sizeLabel;
    std::string fontLabel;
    std::string values[kMaxTextTiles];
    TextTile tiles[kMaxTextTiles];
  };

  struct Model {
    bool panel = false;  // false = toolbar, true = a Contents/Text/More panel
    // Text panel as a tile grid (panel must be true); the row-list fields
    // below are unused then.
    bool textGrid = false;
    const char* sizeLabel = nullptr;  // "14.5 pt"
    const char* fontLabel = nullptr;  // family name
    const TextTile* tiles = nullptr;
    int tileCount = 0;
    int focusedCell = -1;  // TextCell the buttons' cursor sits on; -1 = none shown
    // Toolbar
    const char* chapterTitle = nullptr;
    const char* pageInfo = nullptr;  // "12/40   51%"
    int progressPermille = 0;        // 0..1000 book progress (scrub handle)
    // Panel
    const char* panelTitle = nullptr;
    int itemCount = 0;
    int selectedIndex = -1;  // row the buttons' cursor sits on; -1 = none shown
    std::function<std::string(int)> rowText;
    std::function<std::string(int)> rowValue;
    void (*rowCheckbox)(void* ctx, int index, freeink::ui::ListItem& item) = nullptr;
    void* rowCheckboxContext = nullptr;
    // Tile row: the tool in focus (toolbar) / the open panel (panel). 0..2.
    int activeTool = 0;
    // Button boards keep the theme's denser list row height (as every other
    // list does there); touch boards use FreeInkUI's finger-sized rows.
    bool denseRows = false;
  };

  struct Routed {
    Event event = Event::None;
    int value = 0;           // Tool: tool index; Row: row (or Text grid cell) index
    int permille = -1;       // Scrub: 0..1000 along the track
    bool longPress = false;  // Row: dispatched by a touch long-press (Text grid only)
    bool routed = false;     // the gate was open and a touch frame was routed
    int x = 0;               // touch position of the routed frame (logical px)
    int y = 0;
  };

  explicit ReaderToolbarUi(GfxRenderer& renderer);

  // Screen-entry reset + action wiring. Call once when the overlay opens.
  void begin();
  // What the next render() draws. The strings must stay alive until render()
  // returns; the row callbacks are invoked during render() for the visible rows.
  void setModel(const Model& model) { model_ = model; }
  // Paint into the framebuffer (no refresh, no clear). Run from the render task.
  void render();
  // Route one loop-task input frame; returns the action it mapped to, if any.
  // withLongPress: route touch long-presses (the Text grid). Every tap target
  // on that screen must then accept InputLongPress too, or a slow touch on it
  // is ignored.
  Routed route(const MappedInputManager& input, bool withLongPress = false);

  // Panel list selection/viewport, shared with the reader's input handling.
  // The same fui::ListNav the list-menu screens use: scrollBy() pages the
  // viewport (measured page size, no-op detection), the top/selected fields
  // are the live state, and buildPanel() syncs it into the list each build.
  freeink::ui::ListNav& nav() { return nav_; }
  // Rows one page holds, measured after the first render.
  int visibleRows() const { return nav_.pageRows(); }

  TextGridText& textGridText() { return textGridText_; }
  // Up/Down over the Text grid as last laid out: the cell one row up
  // (rowDirection < 0) or down, keeping the column; wraps past either end.
  int textCellInRow(int cell, int rowDirection, int tileCount) const;

 private:
  static void screenFn(UiScreen& screen, void* user);
  static void onAction(const freeink::ui::ActionEvent& event, void* user);
  void buildToolbar(UiScreen& screen);
  void buildPanel(UiScreen& screen);
  void buildTextGrid(UiScreen& screen);
  void drawTextCell(UiScreen& screen, const freeink::ui::Rect& rect, int cell, const freeink::Icon* icon,
                    const char* label, const char* value);
  void buildToolRow(UiScreen& screen, freeink::ui::LayoutAnchor anchor, int16_t sideInset);

  static constexpr int kTextTileColumns = 4;           // portrait
  static constexpr int kLandscapeTextTileColumns = 6;  // landscape: two rows fit the shorter screen

  Model model_;
  Routed pending_;
  TextGridText textGridText_;
  int textColumns_ = kTextTileColumns;  // columns of the last built Text grid
  freeink::ui::ListNav nav_;

  // Row window materialised for the visible page only (a contents list runs to
  // hundreds of entries; labels are copied here so ListItem can point at them).
  static constexpr int kMaxWindow = 16;
  std::string windowLabels_[kMaxWindow];
  std::string windowValues_[kMaxWindow];
  freeink::ui::ListItem windowItems_[kMaxWindow];
  // fui::ButtonProps / ListProps / HeaderProps embed a 324-byte StyleSet: keep
  // them off the stack (AGENTS.md: locals stay under 256 bytes).
  freeink::ui::ButtonProps stepProps_;
  freeink::ui::ListProps listProps_;
  freeink::ui::Rect pageIndicatorRect_{};
};
