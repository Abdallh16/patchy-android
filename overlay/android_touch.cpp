// Patchy Android: touch adaptation. Installed by scripts/patch_upstream.py.
//  - touch-sized controls, kinetic scrolling, bigger menus
//  - dialogs that are wider/taller than the phone screen get wrapped into a scroll area
//  - phone shell: bottom bar (tools sheet, options, panels, undo, redo, menu, AI agent),
//    the right-hand panel column becomes a full-screen "Panels" view
//  - canvas gestures: two-finger pan and pinch zoom; one finger draws (press delayed ~70 ms
//    so a second finger can arrive first)
#include "ui/android_glyphs.hpp"
#include "ui/panel_column.hpp"

#include <QAbstractSpinBox>
#include <QActionGroup>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QFile>
#include <QTextStream>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QMenu>
#include <QMenuBar>
#include <QMouseEvent>
#include <QNativeGestureEvent>
#include <QPointer>
#include <QPointingDevice>
#include <QPushButton>
#include <QRadioButton>
#include <QScreen>
#include <QScrollArea>
#include <QScroller>
#include <QSlider>
#include <QSplitter>
#include <QTabWidget>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QTouchEvent>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <QWindow>
#include <memory>

namespace patchy_android {

void dump_dialog(QDialog* d) {
  QFile f(QStringLiteral("/data/data/org.qtproject.example.patchy/files/layout-diag.txt"));
  if (!f.open(QIODevice::Append | QIODevice::Text)) { return; }
  QTextStream o(&f);
  o << "== dialog " << d->objectName() << " size=" << d->width() << "x" << d->height() << "\n";
  for (QWidget* w : d->findChildren<QWidget*>()) {
    if (!w->isVisible()) { continue; }
    const QPoint tl = w->mapTo(d, QPoint(0, 0));
    if (tl.x() + w->width() > d->width() || w->minimumSizeHint().width() > d->width() - 20) {
      o << w->metaObject()->className() << " '" << w->objectName() << "' x=" << tl.x() << " w=" << w->width() << " minHint=" << w->minimumSizeHint().width() << "\n";
    }
  }
}

void open_agent_dialog(QWidget* parent);

namespace {

bool is_canvas_widget(const QWidget* w) {
  return w != nullptr && QString::fromLatin1(w->metaObject()->className()).endsWith(QLatin1String("CanvasWidget"));
}

// ------------------------------------------------------------------ dialogs
bool wrap_in_scroll(QDialog* d, const QSize& avail) {
  QLayout* old = d->layout();
  if (old == nullptr) { return false; }
  auto* inner = new QWidget();
  inner->setObjectName(QStringLiteral("touchDialogInner"));
  QLayout* nl = nullptr;
  QList<QWidget*> kids;
  QList<bool> kid_hidden;
  for (QObject* c : d->children()) {
    if (auto* cw = qobject_cast<QWidget*>(c)) { kids.append(cw); kid_hidden.append(cw->isHidden()); }
  }
  QDialogButtonBox* keep_box = nullptr;
  if (auto* box = qobject_cast<QBoxLayout*>(old)) {
    auto* nb = new QBoxLayout(box->direction(), inner);
    nl = nb;
    QList<int> stretches;
    QList<QLayoutItem*> items;
    for (int i = 0; i < box->count(); ++i) { items.append(box->itemAt(i)); stretches.append(box->stretch(i)); }
    int pos = 0;
    for (int i = 0; i < items.size(); ++i) {
      QLayoutItem* it = items[i];
      if (it->widget() != nullptr && qobject_cast<QDialogButtonBox*>(it->widget()) != nullptr) { keep_box = qobject_cast<QDialogButtonBox*>(it->widget()); continue; }
      box->removeItem(it);
      nb->addItem(it);
      nb->setStretch(pos++, stretches[i]);
    }
  } else if (auto* grid = qobject_cast<QGridLayout*>(old)) {
    auto* ng = new QGridLayout(inner);
    nl = ng;
    struct Cell { QLayoutItem* it; int r, c, rs, cs; };
    QList<Cell> cells;
    for (int i = 0; i < grid->count(); ++i) {
      Cell cell{grid->itemAt(i), 0, 0, 1, 1};
      grid->getItemPosition(i, &cell.r, &cell.c, &cell.rs, &cell.cs);
      cells.append(cell);
    }
    for (const auto& cell : cells) {
      if (cell.it->widget() != nullptr && qobject_cast<QDialogButtonBox*>(cell.it->widget()) != nullptr) { keep_box = qobject_cast<QDialogButtonBox*>(cell.it->widget()); continue; }
      grid->removeItem(cell.it);
      ng->addItem(cell.it, cell.r, cell.c, cell.rs, cell.cs);
    }
    for (int r = 0; r < grid->rowCount(); ++r) { ng->setRowStretch(r, grid->rowStretch(r)); ng->setRowMinimumHeight(r, grid->rowMinimumHeight(r)); }
    for (int c = 0; c < grid->columnCount(); ++c) { ng->setColumnStretch(c, grid->columnStretch(c)); ng->setColumnMinimumWidth(c, grid->columnMinimumWidth(c)); }
    ng->setHorizontalSpacing(grid->horizontalSpacing());
    ng->setVerticalSpacing(grid->verticalSpacing());
  } else if (auto* form = qobject_cast<QFormLayout*>(old)) {
    auto* nf = new QFormLayout(inner);
    nl = nf;
    struct Cell { QLayoutItem* it; int row; QFormLayout::ItemRole role; };
    QList<Cell> cells;
    for (int i = 0; i < form->count(); ++i) {
      Cell cell{form->itemAt(i), 0, QFormLayout::FieldRole};
      form->getItemPosition(i, &cell.row, &cell.role);
      cells.append(cell);
    }
    for (const auto& cell : cells) {
      if (cell.it->widget() != nullptr && qobject_cast<QDialogButtonBox*>(cell.it->widget()) != nullptr) { keep_box = qobject_cast<QDialogButtonBox*>(cell.it->widget()); continue; }
      form->removeItem(cell.it);
      nf->setItem(cell.row, cell.role, cell.it);
    }
    nf->setRowWrapPolicy(QFormLayout::WrapAllRows);
    nf->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    nf->setHorizontalSpacing(form->horizontalSpacing());
    nf->setVerticalSpacing(form->verticalSpacing());
  } else {
    delete inner;
    return false;
  }
  nl->setContentsMargins(old->contentsMargins());
  nl->setSpacing(old->spacing());
  old->setContentsMargins(0, 0, 0, 0);
  auto* sa = new QScrollArea(d);
  sa->setFrameShape(QFrame::NoFrame);
  sa->setWidgetResizable(true);
  sa->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
  sa->setWidget(inner);
  QScroller::grabGesture(sa->viewport(), QScroller::LeftMouseButtonGesture);
  if (auto* ob = qobject_cast<QBoxLayout*>(old)) {
    ob->insertWidget(0, sa, 1);
  } else {
    old->addWidget(sa);
  }
  // Items moved between layouts keep their old parent widget; reparent them into the scrolled page.
  for (int i = 0; i < kids.size(); ++i) {
    QWidget* cw = kids[i];
    if (cw == keep_box || cw == sa || cw == inner) { continue; }
    cw->setParent(inner);
    if (!kid_hidden[i]) { cw->show(); }
  }
  d->setMinimumSize(0, 0);
  d->setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
  d->setProperty("touchWrapped", true);
  d->resize(avail);
  return true;
}

void fit_dialog(QDialog* d) {
  if (d->property("touchFit").toBool() || !d->isWindow()) { return; }
  d->setProperty("touchFit", true);
  const QString name = d->objectName();
  if (name == QLatin1String("androidAgentDialog") || name == QLatin1String("androidToolsSheet")) { return; }
  QScreen* sc = d->screen() != nullptr ? d->screen() : QApplication::primaryScreen();
  if (sc == nullptr) { return; }
  const QRect avail = sc->availableGeometry();
  for (auto* f : d->findChildren<QFormLayout*>()) {
    if (f->rowWrapPolicy() == QFormLayout::DontWrapRows) { f->setRowWrapPolicy(QFormLayout::WrapLongRows); }
  }
  if (name == QLatin1String("patchyNewDocumentDialog")) {
    // preset list beside the settings is too wide for a phone: stack them
    for (auto* hb : d->findChildren<QHBoxLayout*>()) {
      if (hb->count() == 2 && hb->itemAt(0)->layout() != nullptr && hb->itemAt(1)->layout() != nullptr) {
        hb->setDirection(QBoxLayout::TopToBottom);
      }
    }
    d->setStyleSheet(d->styleSheet() + QStringLiteral(
        "QDialog#patchyNewDocumentDialog QListWidget#newDocumentPresetList{min-width:1px;}"));
    for (auto* w : d->findChildren<QWidget*>()) {
      if (w->objectName() == QLatin1String("newDocumentChipRow")) { w->hide(); }
    }
  }
  for (auto* lb : d->findChildren<QLabel*>()) {
    if (lb->text().size() > 18 && lb->textFormat() != Qt::RichText) { lb->setWordWrap(true); }
  }
  QLayout* l = d->layout();
  if (l == nullptr) { return; }
  const QSize need = l->totalMinimumSize().expandedTo(d->minimumSize());
  if (need.width() <= avail.width() && need.height() <= avail.height()) { return; }
  wrap_in_scroll(d, avail.size());
}

// ------------------------------------------------------------------ control polish
void polish_widget(QWidget* w) {
  if (w->property("touchPolished").toBool()) { return; }
  w->setProperty("touchPolished", true);
  const QString name = w->objectName();
  if (name.startsWith(QLatin1String("android"))) { return; }
  if (qobject_cast<QMenu*>(w) != nullptr) {
    w->setStyleSheet(w->styleSheet() + QStringLiteral("QMenu::item{padding:12px 28px 12px 18px;min-height:24px;}"));
    return;
  }
  if (auto* sa = qobject_cast<QScrollArea*>(w)) {
    QScroller::grabGesture(sa->viewport(), QScroller::LeftMouseButtonGesture);
    return;
  }
  const bool in_toolbar = w->parentWidget() != nullptr && qobject_cast<QToolBar*>(w->parentWidget()) != nullptr;
  if (qobject_cast<QPushButton*>(w) != nullptr) {
    w->setMinimumHeight(qMax(w->minimumHeight(), 42));
  } else if (qobject_cast<QComboBox*>(w) != nullptr || qobject_cast<QAbstractSpinBox*>(w) != nullptr) {
    w->setMinimumHeight(qMax(w->minimumHeight(), 40));
  } else if (qobject_cast<QLineEdit*>(w) != nullptr) {
    const auto* parent = w->parentWidget();
    if (parent == nullptr || (qobject_cast<const QAbstractSpinBox*>(parent) == nullptr && qobject_cast<const QComboBox*>(parent) == nullptr)) {
      w->setMinimumHeight(qMax(w->minimumHeight(), 40));
    }
  } else if (qobject_cast<QToolButton*>(w) != nullptr) {
    if (!in_toolbar && qobject_cast<QTabBar*>(w->parentWidget()) == nullptr) {
      w->setMinimumSize(qMax(w->minimumWidth(), 38), qMax(w->minimumHeight(), 38));
    }
  } else if (auto* s = qobject_cast<QSlider*>(w)) {
    if (s->orientation() == Qt::Horizontal) { s->setMinimumHeight(qMax(s->minimumHeight(), 36)); }
    else { s->setMinimumWidth(qMax(s->minimumWidth(), 36)); }
  } else if (qobject_cast<QCheckBox*>(w) != nullptr || qobject_cast<QRadioButton*>(w) != nullptr) {
    w->setMinimumHeight(qMax(w->minimumHeight(), 36));
  }
}

// ------------------------------------------------------------------ phone shell
class KeepHidden : public QObject {
 public:
  KeepHidden(QWidget* w, std::function<bool()> allowed) : QObject(w), w_(w), allowed_(std::move(allowed)) { w->installEventFilter(this); }
  bool eventFilter(QObject* o, QEvent* e) override {
    if (o == w_ && e->type() == QEvent::Show && !allowed_()) {
      QTimer::singleShot(0, w_, [w = w_, a = allowed_] { if (!a()) { w->hide(); } });
    }
    return false;
  }
 private:
  QPointer<QWidget> w_;
  std::function<bool()> allowed_;
};

class PhoneShell : public QObject {
 public:
  explicit PhoneShell(QMainWindow* mw) : QObject(mw), mw_(mw) {}

  void build() {
    mw_->setMinimumSize(1, 1);
    if (mw_->centralWidget() != nullptr) { mw_->centralWidget()->setMinimumWidth(1); }
    if (QScreen* sc0 = QApplication::primaryScreen()) { mw_->setMaximumWidth(sc0->availableGeometry().width()); }
    tabs_ = mw_->findChild<QTabWidget*>(QStringLiteral("documentTabs"));
    splitter_ = mw_->findChild<QSplitter*>(QStringLiteral("workspaceSplitter"));
    column_ = mw_->findChild<QWidget*>(QStringLiteral("panelColumn"));
    palette_ = mw_->findChild<QToolBar*>(QStringLiteral("toolPalette"));
    options_ = mw_->findChild<QToolBar*>(QStringLiteral("Options"));
    if (column_ != nullptr) { new KeepHidden(column_, [this] { return panels_mode_; }); column_->hide(); }
    if (palette_ != nullptr) { new KeepHidden(palette_, [] { return false; }); palette_->hide(); }
    if (options_ != nullptr) { new KeepHidden(options_, [this] { return options_wanted_; }); options_->hide(); }
    if (auto* mb = mw_->menuBar()) { new KeepHidden(mb, [] { return false; }); mb->hide(); }

    auto* bar = new QToolBar(mw_);
    bar->setObjectName(QStringLiteral("androidBottomBar"));
    bar->setMovable(false);
    bar->setFloatable(false);
    bar->setAllowedAreas(Qt::BottomToolBarArea);
    bar->setStyleSheet(QStringLiteral("QToolBar#androidBottomBar{background:#161A21;border:none;border-top:1px solid #2A3142;spacing:0;padding:0;}"));
    mw_->addToolBar(Qt::BottomToolBarArea, bar);
    auto* holder = new QWidget();
    holder->setObjectName(QStringLiteral("androidBottomHolder"));
    holder->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    holder->setAttribute(Qt::WA_StyledBackground, true);
    holder->setStyleSheet(QStringLiteral("QWidget#androidBottomHolder{background:#161A21;}"));
    auto* h = new QHBoxLayout(holder);
    h->setContentsMargins(4, 3, 4, 3);
    h->setSpacing(2);
    tool_btn_ = make_button(h, tr_("Tools"), Glyph::Brush, false);
    options_btn_ = make_button(h, tr_("Options"), Glyph::Options, true);
    panels_btn_ = make_button(h, tr_("Panels"), Glyph::Layers, true);
    undo_btn_ = make_button(h, tr_("Undo"), Glyph::Undo, false);
    redo_btn_ = make_button(h, tr_("Redo"), Glyph::Redo, false);
    menu_btn_ = make_button(h, tr_("Menu"), Glyph::Menu, false);
    ai_btn_ = make_button(h, tr_("AI"), Glyph::Sparkle, false);
    ai_btn_->setStyleSheet(QStringLiteral(
        "QToolButton{border:none;color:#FFFFFF;font-size:9px;font-weight:600;border-radius:12px;"
        "background:qlineargradient(x1:0,y1:0,x2:1,y2:1,stop:0 #6A5CFF,stop:1 #3A8DFF);}"
        "QToolButton:pressed{background:#3A62F0;}"));
    ai_btn_->setIcon(glyph_icon(Glyph::Sparkle, QColor(255, 255, 255)));
    bar->addWidget(holder);

    connect(tool_btn_, &QToolButton::clicked, this, [this] { open_tools_sheet(); });
    connect(options_btn_, &QToolButton::toggled, this, [this](bool on) {
      options_wanted_ = on;
      if (options_ != nullptr) { options_->setVisible(on); }
    });
    connect(panels_btn_, &QToolButton::toggled, this, [this](bool on) { set_panels_mode(on); });
    connect(menu_btn_, &QToolButton::clicked, this, [this] { show_main_menu(); });
    connect(ai_btn_, &QToolButton::clicked, this, [this] { open_agent_dialog(mw_); });
    bind_edit_action(undo_btn_, QStringLiteral("Undo"));
    bind_edit_action(redo_btn_, QStringLiteral("Redo"));

    for (int ms : {5000, 15000, 30000}) {
      QTimer::singleShot(ms, this, [this, ms] { dump_layout(QString::number(ms)); });
    }
    // The tool button shows the current tool.
    if (QActionGroup* g = tool_group()) {
      connect(g, &QActionGroup::triggered, this, [this](QAction* a) { update_tool_icon(a); });
      update_tool_icon(g->checkedAction());
    }
  }

  void dump_layout(const QString& tag) {
    QFile f(QStringLiteral("/data/data/org.qtproject.example.patchy/files/layout-diag.txt"));
    if (!f.open(QIODevice::Append | QIODevice::Text)) { return; }
    QTextStream o(&f);
    QScreen* sc = QApplication::primaryScreen();
    o << "== " << tag << " window=" << mw_->width() << "x" << mw_->height() << " minHint=" << mw_->minimumSizeHint().width()
      << " screen=" << (sc ? sc->availableGeometry().width() : -1) << " dpr=" << (sc ? sc->devicePixelRatio() : 0) << "\n";
    const int limit = qMax(200, mw_->width() - 20);
    for (QWidget* w : mw_->findChildren<QWidget*>()) {
      if (!w->isVisible()) { continue; }
      const int mh = w->minimumSizeHint().width();
      if (mh > limit || w->width() > mw_->width() + 5) {
        o << w->metaObject()->className() << " '" << w->objectName() << "' w=" << w->width() << " minHint=" << mh << " min=" << w->minimumWidth() << "\n";
      }
    }
  }
  void go_back_to_canvas() { if (panels_mode_) { panels_btn_->setChecked(false); } }
  bool panels_mode() const { return panels_mode_; }

 private:
  static QString tr_(const char* s) { return QCoreApplication::translate("PatchyAndroid", s); }

  QToolButton* make_button(QHBoxLayout* h, const QString& text, Glyph glyph, bool checkable) {
    auto* b = new QToolButton();
    b->setText(text);
    b->setIcon(glyph_icon(glyph));
    b->setIconSize(QSize(24, 24));
    b->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
    b->setCheckable(checkable);
    b->setMinimumHeight(54);
    b->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    b->setMinimumWidth(0);
    b->setStyleSheet(QStringLiteral(
        "QToolButton{border:none;color:#C9CED8;font-size:9px;border-radius:12px;background:transparent;}"
        "QToolButton:pressed{background:#2A3142;}"
        "QToolButton:checked{color:#9DB9FF;background:#1F2940;}"
        "QToolButton:disabled{color:#5E6573;}"));
    b->setObjectName(QStringLiteral("androidBarButton"));
    h->addWidget(b, 1);
    return b;
  }

  QActionGroup* tool_group() const {
    QActionGroup* best = nullptr;
    for (auto* g : mw_->findChildren<QActionGroup*>()) {
      if (best == nullptr || g->actions().size() > best->actions().size()) { best = g; }
    }
    return best != nullptr && best->actions().size() >= 8 ? best : nullptr;
  }

  void update_tool_icon(QAction* a) {
    if (a == nullptr || a->icon().isNull()) { return; }
    tool_btn_->setIcon(a->icon());
    QString t = a->text();
    t.remove(QLatin1Char('&'));
    t.remove(QLatin1String(" Tool"));
    tool_btn_->setText(t.left(10));
  }

  void bind_edit_action(QToolButton* btn, const QString& prefix) {
    QAction* found = nullptr;
    if (auto* mb = mw_->menuBar()) {
      for (QAction* top : mb->actions()) {
        QString t = top->text();
        t.remove(QLatin1Char('&'));
        if (t != QLatin1String("Edit") || top->menu() == nullptr) { continue; }
        for (QAction* a : top->menu()->actions()) {
          QString at = a->text();
          at.remove(QLatin1Char('&'));
          if (at.startsWith(prefix)) { found = a; break; }
        }
      }
    }
    if (found == nullptr) { btn->setEnabled(false); return; }
    QPointer<QAction> act(found);
    btn->setEnabled(found->isEnabled());
    connect(found, &QAction::changed, btn, [btn, act] { if (act != nullptr) { btn->setEnabled(act->isEnabled()); } });
    connect(btn, &QToolButton::clicked, found, [act] { if (act != nullptr) { act->trigger(); } });
  }

  void set_panels_mode(bool on) {
    panels_mode_ = on;
    if (tabs_ != nullptr) { tabs_->setVisible(!on); }
    if (column_ != nullptr) {
      column_->setVisible(on);
      if (on && splitter_ != nullptr) { splitter_->setSizes({0, qMax(1, splitter_->width())}); }
    }
  }

  void show_main_menu() {
    QMenu menu(mw_);
    if (auto* mb = mw_->menuBar()) {
      for (QAction* a : mb->actions()) {
        if (a->menu() != nullptr && a->isVisible()) { menu.addAction(a); }
      }
    }
    const QSize sh = menu.sizeHint();
    menu.exec(menu_btn_->mapToGlobal(QPoint(menu_btn_->width() - sh.width(), -sh.height())));
  }

  void show_colors() {
    auto* col = qobject_cast<patchy::ui::PanelColumn*>(column_);
    if (col == nullptr) { return; }
    panels_btn_->setChecked(true);
    for (const auto& id : col->panel_ids()) {
      if (id.contains(QLatin1String("olor"))) { col->set_panel_visible(id, true); col->bring_to_front(id); col->set_panel_expanded(id, true); break; }
    }
  }

  void open_tools_sheet() {
    QDialog dlg(mw_);
    dlg.setObjectName(QStringLiteral("androidToolsSheet"));
    dlg.setWindowTitle(tr_("Tools"));
    dlg.setStyleSheet(QStringLiteral(
        "QDialog{background:#0F1115;} QLabel#sheetTitle{color:#F1F3F7;font-size:17px;font-weight:600;}"
        "QPushButton#toolCell{background:#1B2030;border:1px solid #2A3145;border-radius:14px;}"
        "QPushButton#toolCell:pressed{background:#2A3142;}"
        "QPushButton#toolCell[active=true]{background:#1F2F57;border:1px solid #5B8CFF;}"
        "QPushButton#toolCell:disabled{background:#14171E;}"
        "QLabel#cellText{color:#C9D4F5;font-size:10px;background:transparent;}"
        "QPushButton#colorsBtn{background:#1F2533;color:#D5DAE6;border:1px solid #2C3448;border-radius:12px;padding:12px;font-size:15px;}"
        "QToolButton#sheetClose{background:transparent;border:none;border-radius:24px;}"));
    auto* root = new QVBoxLayout(&dlg);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    auto* head = new QWidget(&dlg);
    head->setStyleSheet(QStringLiteral("background:#161A21;"));
    head->setFixedHeight(60);
    auto* hl = new QHBoxLayout(head);
    hl->setContentsMargins(8, 4, 8, 4);
    auto* close = new QToolButton(head);
    close->setObjectName(QStringLiteral("sheetClose"));
    close->setIcon(glyph_icon(Glyph::Close));
    close->setIconSize(QSize(24, 24));
    close->setFixedSize(48, 48);
    auto* title = new QLabel(tr_("Tools"), head);
    title->setObjectName(QStringLiteral("sheetTitle"));
    hl->addWidget(close);
    hl->addWidget(title, 1);
    root->addWidget(head);
    auto* area = new QScrollArea(&dlg);
    area->setFrameShape(QFrame::NoFrame);
    area->setWidgetResizable(true);
    area->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* page = new QWidget();
    page->setStyleSheet(QStringLiteral("background:#0F1115;"));
    auto* v = new QVBoxLayout(page);
    v->setContentsMargins(12, 12, 12, 12);
    auto* colors = new QPushButton(tr_("Colors and swatches"));
    colors->setObjectName(QStringLiteral("colorsBtn"));
    v->addWidget(colors);
    auto* grid = new QGridLayout();
    grid->setSpacing(8);
    v->addLayout(grid);
    v->addStretch(1);
    area->setWidget(page);
    QScroller::grabGesture(area->viewport(), QScroller::LeftMouseButtonGesture);
    root->addWidget(area, 1);
    connect(close, &QToolButton::clicked, &dlg, &QDialog::reject);
    bool open_colors = false;
    connect(colors, &QPushButton::clicked, &dlg, [&dlg, &open_colors] { open_colors = true; dlg.accept(); });
    int index = 0;
    if (QActionGroup* g = tool_group()) {
      for (QAction* a : g->actions()) {
        QString text = a->text();
        text.remove(QLatin1Char('&'));
        if (text.isEmpty() || a->isSeparator()) { continue; }
        text.remove(QLatin1String(" Tool"));
        auto* cell = new QPushButton();
        cell->setObjectName(QStringLiteral("toolCell"));
        cell->setProperty("active", a->isChecked());
        cell->setEnabled(a->isEnabled());
        cell->setMinimumSize(76, 84);
        auto* cl = new QVBoxLayout(cell);
        cl->setContentsMargins(4, 8, 4, 6);
        cl->setSpacing(4);
        auto* ic = new QLabel(cell);
        ic->setPixmap(a->icon().pixmap(QSize(30, 30)));
        ic->setAlignment(Qt::AlignCenter);
        ic->setAttribute(Qt::WA_TransparentForMouseEvents);
        auto* tx = new QLabel(text, cell);
        tx->setObjectName(QStringLiteral("cellText"));
        tx->setAlignment(Qt::AlignCenter);
        tx->setWordWrap(true);
        tx->setAttribute(Qt::WA_TransparentForMouseEvents);
        cl->addWidget(ic);
        cl->addWidget(tx);
        grid->addWidget(cell, index / 4, index % 4);
        ++index;
        QPointer<QAction> act(a);
        connect(cell, &QPushButton::clicked, &dlg, [&dlg, act] { if (act != nullptr) { act->trigger(); } dlg.accept(); });
      }
    }
    for (int c = 0; c < 4; ++c) { grid->setColumnStretch(c, 1); }
    if (QScreen* sc1 = QApplication::primaryScreen()) { dlg.resize(sc1->availableGeometry().size()); } else { dlg.resize(mw_->size()); }
    dlg.exec();
    if (open_colors) { show_colors(); }
  }

  QPointer<QMainWindow> mw_;
  QPointer<QTabWidget> tabs_;
  QPointer<QSplitter> splitter_;
  QPointer<QWidget> column_;
  QPointer<QToolBar> palette_;
  QPointer<QToolBar> options_;
  QToolButton* tool_btn_{};
  QToolButton* options_btn_{};
  QToolButton* panels_btn_{};
  QToolButton* undo_btn_{};
  QToolButton* redo_btn_{};
  QToolButton* menu_btn_{};
  QToolButton* ai_btn_{};
  bool panels_mode_{false};
  bool options_wanted_{false};
};

PhoneShell* g_shell = nullptr;

// ------------------------------------------------------------------ app-wide filter
class TouchFilter : public QObject {
 public:
  TouchFilter() { hold_.setSingleShot(true); hold_.setInterval(70); QObject::connect(&hold_, &QTimer::timeout, &hold_, [this] { flush_press(); }); }

  bool eventFilter(QObject* o, QEvent* e) override {
    switch (e->type()) {
      case QEvent::Polish: {
        if (auto* w = qobject_cast<QWidget*>(o)) {
          const QString cn = QString::fromLatin1(w->metaObject()->className());
          if (cn.endsWith(QLatin1String("StartPanel")) || w->objectName() == QLatin1String("workspaceSplitter")) {
            w->setMinimumWidth(1);  // an explicit minimum overrides the layout hint, so the window never grows past the screen
          }
          polish_widget(w);
          if (auto* d = qobject_cast<QDialog*>(w)) { fit_dialog(d); }
        }
        return false;
      }
      case QEvent::Show: {
        if (auto* d = qobject_cast<QDialog*>(o)) {
          if (d->property("touchWrapped").toBool() && d->isWindow()) {
            QScreen* sc = d->screen() != nullptr ? d->screen() : QApplication::primaryScreen();
            if (sc != nullptr) {
              const QRect r = sc->availableGeometry();
              QPointer<QDialog> pd(d);
              d->setGeometry(r);
              QTimer::singleShot(0, d, [pd, r] { if (pd != nullptr) { pd->setGeometry(r); } });
              QTimer::singleShot(1500, d, [pd] { if (pd != nullptr) { dump_dialog(pd); } });
            }
          }
        }
        return false;
      }
      case QEvent::TouchBegin:
      case QEvent::TouchUpdate:
      case QEvent::TouchEnd:
      case QEvent::TouchCancel:
        if (qobject_cast<QWindow*>(o) != nullptr) { return on_touch(static_cast<QTouchEvent*>(e)); }
        return false;
      case QEvent::MouseButtonPress:
      case QEvent::MouseMove:
      case QEvent::MouseButtonRelease:
        if (auto* win = qobject_cast<QWindow*>(o)) { return on_mouse(win, static_cast<QMouseEvent*>(e)); }
        return false;
      case QEvent::KeyPress: {
        auto* ke = static_cast<QKeyEvent*>(e);
        if (ke->key() == Qt::Key_Back) { ke->accept(); return on_back(); }
        return false;
      }
      case QEvent::KeyRelease: {
        auto* ke = static_cast<QKeyEvent*>(e);
        if (ke->key() == Qt::Key_Back) { ke->accept(); return true; }  // an unaccepted Back release would close the window
        return false;
      }
      default:
        return false;
    }
  }

 private:
  bool on_back() {
    if (QWidget* modal = QApplication::activeModalWidget()) {
      if (auto* d = qobject_cast<QDialog*>(modal)) { d->reject(); return true; }
      return false;
    }
    if (QApplication::activePopupWidget() != nullptr) { return false; }
    if (auto* d = qobject_cast<QDialog*>(QApplication::activeWindow())) { d->reject(); return true; }
    if (g_shell != nullptr && g_shell->panels_mode()) { g_shell->go_back_to_canvas(); return true; }
    return true;  // never leave the app (and lose work) with the Back button
  }

  // ---- canvas: delay the synthesized press so a second finger can turn it into a gesture
  enum class Phase { Idle, Pending, Drawing, Gesture };

  void flush_press() {
    if (phase_ != Phase::Pending || !press_ || win_ == nullptr) { return; }
    phase_ = Phase::Drawing;
    replaying_ = true;
    QCoreApplication::sendEvent(win_, press_.get());
    last_.reset(press_->clone());
    if (move_) { QCoreApplication::sendEvent(win_, move_.get()); last_.reset(move_->clone()); }
    replaying_ = false;
  }

  bool on_mouse(QWindow* win, QMouseEvent* me) {
    if (replaying_ || me->source() == Qt::MouseEventNotSynthesized) { return false; }
    switch (me->type()) {
      case QEvent::MouseButtonPress: {
        if (suppress_) { return true; }
        if (me->button() != Qt::LeftButton) { return false; }
        QWidget* under = QApplication::widgetAt(me->globalPosition().toPoint());
        if (!is_canvas_widget(under)) { phase_ = Phase::Idle; return false; }
        canvas_ = under;
        win_ = win;
        press_.reset(me->clone());
        move_.reset();
        phase_ = Phase::Pending;
        hold_.start();
        return true;
      }
      case QEvent::MouseMove: {
        if (suppress_) { return true; }
        if (phase_ == Phase::Pending) { move_.reset(me->clone()); return true; }
        if (phase_ == Phase::Drawing) { last_.reset(me->clone()); }
        return false;
      }
      case QEvent::MouseButtonRelease: {
        if (suppress_) { return true; }
        if (phase_ == Phase::Pending) { hold_.stop(); flush_press(); phase_ = Phase::Idle; return false; }
        phase_ = Phase::Idle;
        return false;
      }
      default:
        return false;
    }
  }

  bool on_touch(QTouchEvent* te) {
    QList<QPointF> active;
    for (const auto& p : te->points()) {
      if (p.state() != QEventPoint::State::Released) { active.append(p.globalPosition()); }
    }
    if (te->type() == QEvent::TouchBegin) { suppress_ = false; gesture_valid_ = false; }
    if (active.size() >= 2) {
      if (phase_ == Phase::Pending) { hold_.stop(); press_.reset(); move_.reset(); }
      else if (phase_ == Phase::Drawing && last_ && win_ != nullptr) {
        QMouseEvent rel(QEvent::MouseButtonRelease, last_->position(), last_->globalPosition(), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        replaying_ = true;
        QCoreApplication::sendEvent(win_, &rel);
        replaying_ = false;
      }
      if (phase_ != Phase::Gesture) {
        phase_ = Phase::Gesture;
        suppress_ = true;
        gesture_valid_ = false;
        if (canvas_ == nullptr || !is_canvas_widget(canvas_)) {
          QWidget* under = QApplication::widgetAt(active[0].toPoint());
          canvas_ = is_canvas_widget(under) ? under : nullptr;
        }
      }
      if (canvas_ != nullptr) { apply_gesture(active); }
    } else if (phase_ == Phase::Gesture) {
      gesture_valid_ = false;  // one finger left: wait for all to lift
    }
    if (active.isEmpty() && (te->type() == QEvent::TouchEnd || te->type() == QEvent::TouchCancel)) {
      if (phase_ == Phase::Gesture && canvas_ != nullptr && scroll_started_) {
        const QPointF g = last_centroid_;
        QWheelEvent end(canvas_->mapFromGlobal(g), g, QPoint(), QPoint(), Qt::NoButton, Qt::NoModifier, Qt::ScrollEnd, false);
        QCoreApplication::sendEvent(canvas_, &end);
      }
      scroll_started_ = false;
      gesture_valid_ = false;
      if (phase_ == Phase::Gesture) { phase_ = Phase::Idle; }
    }
    return false;
  }

  void apply_gesture(const QList<QPointF>& pts) {
    QPointF centroid;
    for (const auto& p : pts) { centroid += p; }
    centroid /= pts.size();
    const QPointF d = pts[0] - pts[1];
    const double dist = std::sqrt(d.x() * d.x() + d.y() * d.y());
    if (gesture_valid_ && dist > 1.0 && last_dist_ > 1.0) {
      const QPointF delta = centroid - last_centroid_;
      const double factor = dist / last_dist_;
      const QPointF local = canvas_->mapFromGlobal(centroid);
      if (std::abs(factor - 1.0) > 0.004) {
        QNativeGestureEvent zoom(Qt::ZoomNativeGesture, QPointingDevice::primaryPointingDevice(), 2, local, centroid, centroid, factor - 1.0, QPointF());
        QCoreApplication::sendEvent(canvas_, &zoom);
      }
      if (std::abs(delta.x()) >= 1.0 || std::abs(delta.y()) >= 1.0) {
        const QPoint px(qRound(delta.x()), qRound(delta.y()));
        QWheelEvent pan(local, centroid, px, px * 2, Qt::NoButton, Qt::NoModifier, scroll_started_ ? Qt::ScrollUpdate : Qt::ScrollBegin, false);
        QCoreApplication::sendEvent(canvas_, &pan);
        scroll_started_ = true;
      }
    }
    last_centroid_ = centroid;
    last_dist_ = dist;
    gesture_valid_ = true;
  }

  Phase phase_{Phase::Idle};
  bool suppress_{false};
  bool replaying_{false};
  bool gesture_valid_{false};
  bool scroll_started_{false};
  QPointF last_centroid_;
  double last_dist_{0};
  QPointer<QWindow> win_;
  QPointer<QWidget> canvas_;
  std::unique_ptr<QMouseEvent> press_;
  std::unique_ptr<QMouseEvent> move_;
  std::unique_ptr<QMouseEvent> last_;
  QTimer hold_;
};

}  // namespace

void install_touch_app() {
  static TouchFilter* filter = nullptr;
  if (filter == nullptr) {
    filter = new TouchFilter();
    qApp->installEventFilter(filter);
  }
}

void install_phone_ui(QMainWindow* window) {
  if (window == nullptr || g_shell != nullptr) { return; }
  g_shell = new PhoneShell(window);
  g_shell->build();
}

}  // namespace patchy_android
// ci retrigger: maven 429
