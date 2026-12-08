// menu — a pull-down menu bar (File / Edit / Selection / View / Help) in the
// top bar. The menu code lives in menubar.hpp; this file only declares the
// menus and a small content area that shows what was picked.
#include <liteui/liteui.hpp>
#include "menubar.hpp"
#include "topbar.hpp"

#include <memory>
#include <string>
#include <vector>

// App state the menu items act on.
struct AppState {
  std::string lastAction = "Pick something from a menu.";
  bool showStatus = true;
  bool wordWrap = false;
  bool hasSelection = false;
};

int main() {
  auto app = std::make_shared<AppState>();

  // Every item just records what happened; a real app would do real work.
  auto say = [app](std::string what) {
    return [app, what = std::move(what)] { app->lastAction = what; };
  };

  const KeyModifiers ctrl{.ctrl = true};
  const KeyModifiers ctrlShift{.shift = true, .ctrl = true};

  std::vector<Menu> menus = {
      {"File",
       {
           {"New File", Key::N, ctrl, say("File > New File")},
           {"Open...", Key::O, ctrl, say("File > Open...")},
           {"Save", Key::S, ctrl, say("File > Save")},
           {"Save As...", Key::S, ctrlShift, say("File > Save As...")},
           MenuItem::sep(),
           {"Exit", Key::Unknown, {}, [] {
              if (LiteUI *ui = LiteUI::current())
                ui->requestClose();
            }},
       }},
      {"Edit",
       {
           {"Undo", Key::Z, ctrl, say("Edit > Undo")},
           {"Redo", Key::Y, ctrl, say("Edit > Redo")},
           MenuItem::sep(),
           {"Cut", Key::X, ctrl, say("Edit > Cut"),
            [app] { return app->hasSelection; }},
           {"Copy", Key::C, ctrl, say("Edit > Copy"),
            [app] { return app->hasSelection; }},
           // Always disabled here, to show the greyed-out look.
           {"Paste", Key::V, ctrl, say("Edit > Paste"), [] { return false; }},
       }},
      {"Selection",
       {
           {"Select All", Key::A, ctrl, [app] {
              app->hasSelection = true;
              app->lastAction = "Selection > Select All (Cut and Copy enabled)";
            }},
           {"Clear Selection", Key::D, ctrl, [app] {
              app->hasSelection = false;
              app->lastAction = "Selection > Clear Selection";
            }},
           {"Invert Selection", Key::I, ctrlShift,
            say("Selection > Invert Selection")},
       }},
      {"View",
       {
           {"Status Line", Key::Unknown, {},
            [app] { app->showStatus = !app->showStatus; }, {},
            [app] { return app->showStatus; }},
           {"Word Wrap", Key::Unknown, {},
            [app] { app->wordWrap = !app->wordWrap; }, {},
            [app] { return app->wordWrap; }},
       }},
      {"Help",
       {
           {"About", Key::F1, {}, say("Help > About")},
       }},
  };

  auto menuState = std::make_shared<MenuState>(menus.size());

  // Content under the top bar.
  Text last;
  last.fontSize = 16;
  last.color = Color{225, 225, 225};
  last.label =
      std::function<std::string()>([app] { return app->lastAction; });

  Text status;
  status.fontSize = 12;
  status.color = Color{200, 200, 200};
  status.label = std::function<std::string()>([app] {
    return std::string(app->hasSelection ? "Selection: yes" : "Selection: none") +
           (app->wordWrap ? "   |   Word wrap: on" : "   |   Word wrap: off");
  });

  View content;
  content.style.direction = FlexDirection::Column;
  content.style.alignItems = Align::Center;
  content.style.justifyContent = Justify::Center;
  content.style.width = Size::full();
  content.style.flexGrow = 1;
  content.addChild(last);

  View statusBar;
  statusBar.style.direction = FlexDirection::Row;
  statusBar.style.alignItems = Align::Center;
  statusBar.style.width = Size::full();
  statusBar.style.height = Size::pixel(24);
  statusBar.style.flexShrink = 0;
  statusBar.style.padding = EdgeInsets{0, 12, 0, 12};
  statusBar.style.backgroundColor = Color{0, 98, 163};
  statusBar.style.display = std::function<Display()>(
      [app] { return app->showStatus ? Display::Flex : Display::None; });
  statusBar.addChild(status);

  View root;
  root.style.direction = FlexDirection::Column;
  root.style.width = Size::full();
  root.style.height = Size::full();
  root.style.backgroundColor = Color{30, 30, 33};
  root.addChild(makeTopBar("Menu demo", makeMenuHeaders(menus, menuState),
                           [menuState] { menuState->close(); }));
  root.addChild(std::move(content));
  root.addChild(std::move(statusBar));
  addMenuOverlay(root, menus, menuState); // last, so it draws on top

  LiteUI ui("Menu demo", 800, 500);
  installMenuShortcuts(ui, menus, menuState);
  ui.setRoot(root);
  ui.run();
  return 0;
}
