// menu — a pull-down menu bar (File / Edit / Selection / View / Help) in the
// top bar, over a page of form controls. The menu code lives in menubar.hpp
// and the controls in inputs.hpp; this file declares the menus, lays the
// controls out, and shows what was picked.
#include <liteui/liteui.hpp>
#include "inputs.hpp"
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

  // ---- form state: shared_ptrs so every lambda keeps it alive ----
  auto name = std::make_shared<std::string>("Ada");
  auto subscribe = std::make_shared<bool>(true);
  auto size = std::make_shared<std::string>("Medium");
  auto notifications = std::make_shared<bool>(true);
  auto quantity = std::make_shared<int>(3);
  auto volume = std::make_shared<float>(40.0f);
  auto brightness = std::make_shared<float>(128.0f);
  auto balance = std::make_shared<float>(0.0f);
  auto country = std::make_shared<std::string>("Sri Lanka");
  auto tab = std::make_shared<int>(0);
  auto deleteOpen = std::make_shared<bool>(false);

  inputs::Overlays overlays; // select backdrop + confirm dialog

  using inputs::makeDynLabel;
  using inputs::makeLabel;
  using inputs::makeSection;

  auto valueLabel = [](const char *what, std::shared_ptr<float> v) {
    return makeDynLabel(
        [what, v] { return std::string(what) + ": " + std::to_string(int(*v)); },
        13);
  };
  auto sliderBlock = [&](const char *what, std::shared_ptr<float> v, float lo,
                         float hi) {
    View b;
    b.style.direction = FlexDirection::Column;
    b.style.gap = 2;
    b.style.flexShrink = 0;
    b.addChild(valueLabel(what, v));
    b.addChild(inputs::makeSlider(v, lo, hi));
    return b;
  };

  // Left column: text, checkbox, radio, toggle, stepper.
  View left;
  left.style.direction = FlexDirection::Column;
  left.style.gap = 18;
  left.style.width = Size::pixel(280);
  left.style.flexShrink = 0;
  left.addChild(makeSection(
      "Name", inputs::makeTextField(*name, "Enter your name...",
                                    [name](const std::string &s) { *name = s; })));
  left.addChild(makeSection(
      "Subscribe", inputs::makeCheckbox(subscribe, "Email me about updates")));
  left.addChild(makeSection(
      "Size", inputs::makeRadioGroup({"Small", "Medium", "Large"}, size)));
  left.addChild(makeSection("Notifications", inputs::makeToggle(notifications)));
  left.addChild(makeSection("Quantity", inputs::makeStepper(quantity, 0, 10)));

  // Right column: sliders, select, tabs, a destructive button + dialog.
  View right;
  right.style.direction = FlexDirection::Column;
  right.style.gap = 18;
  right.style.width = Size::pixel(300);
  right.style.flexShrink = 0;
  right.addChild(makeSection(
      "Levels",
      [&] {
        View col;
        col.style.direction = FlexDirection::Column;
        col.style.gap = 8;
        col.addChild(sliderBlock("Volume", volume, 0.0f, 100.0f));
        col.addChild(sliderBlock("Brightness", brightness, 0.0f, 255.0f));
        col.addChild(sliderBlock("Balance", balance, -100.0f, 100.0f));
        return col;
      }()));
  right.addChild(makeSection(
      "Country",
      inputs::makeSelect({"Sri Lanka", "India", "Japan", "Germany", "Brazil"},
                         country, overlays)));
  right.addChild(makeSection(
      "Details",
      inputs::makeTabs({"Overview", "Specs", "Reviews"},
                       {"This is the overview panel.",
                        "Specs: 128GB, 8GB RAM, USB-C.",
                        "Works great, according to a happy user."},
                       tab)));
  right.addChild(makeSection(
      "Danger zone",
      inputs::makeButton("Delete Account", [deleteOpen] { *deleteOpen = true; },
                         inputs::kDanger, inputs::kDangerHover, 140,
                         Color{255, 255, 255})));
  inputs::addConfirmDialog(
      overlays, deleteOpen, "Delete Account?",
      "This will permanently delete your account and all associated data. "
      "This action cannot be undone.",
      "Delete", [app, name] { app->lastAction = "Deleted account of " + *name; });

  View columns;
  columns.style.direction = FlexDirection::Row;
  columns.style.alignItems = Align::Start;
  columns.style.gap = 48;
  columns.style.flexShrink = 0;
  columns.addChild(std::move(left));
  columns.addChild(std::move(right));

  // Scrolling page: takes the space between the top bar and the status line.
  View content;
  content.style.direction = FlexDirection::Column;
  content.style.gap = 20;
  content.style.width = Size::full();
  content.style.flexGrow = 1;
  content.style.padding = EdgeInsets::all(24);
  content.style.overflowY = Overflow::Auto;
  content.addChild(makeDynLabel([app] { return app->lastAction; }, 15));
  content.addChild(std::move(columns));

  Text status;
  status.fontSize = 12;
  status.color = Color{235, 235, 235};
  status.label = std::function<std::string()>([app, name, quantity] {
    return std::string(app->hasSelection ? "Selection: yes" : "Selection: none") +
           (app->wordWrap ? "   |   Word wrap: on" : "   |   Word wrap: off") +
           "   |   Name: " + *name + "   |   Qty: " + std::to_string(*quantity);
  });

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
  overlays.addTo(root);                   // select backdrop, confirm dialog
  addMenuOverlay(root, menus, menuState); // last, so it draws on top

  LiteUI ui("Menu demo", 800, 560);
  installMenuShortcuts(ui, menus, menuState, [&overlays] { overlays.closeAll(); });
  ui.setRoot(root);
  ui.run();
  return 0;
}
