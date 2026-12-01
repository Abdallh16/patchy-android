// Patchy Android: in-app AI agent with a custom provider (any OpenAI-compatible
// /chat/completions endpoint: base URL + API key + model). The agent edits through
// Patchy's own MCP tool surface (the app's local MCP attachment socket, the same interface
// desktop AI clients use), which includes execute_script with the complete scripting API
// (every tool, layer operation, filter, selection, brush, path, and menu command through
// patchy.ui.runCommand). Two local tools are added: get_help (bundled API docs, chunked and
// searchable) and look (canvas or window screenshot, described by an optional separate
// vision model).
#include "ui/android_glyphs.hpp"
#include "ui/mcp_attachment.hpp"

#include <QApplication>
#include <QBuffer>
#include <QCheckBox>
#include <QDialog>
#include <QFile>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QLocalSocket>
#include <QMap>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QScrollBar>
#include <QScroller>
#include <QSettings>
#include <QSslSocket>
#include <QStackedWidget>
#include <QTimer>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>
#include <functional>

namespace patchy_android {
namespace {

constexpr int kMaxRounds = 40;
constexpr int kMaxToolText = 24000;
constexpr int kHelpChunk = 20000;

QString default_system_prompt() {
  return QStringLiteral(
      "You are the built-in assistant of Patchy, a layered image editor (PSD-compatible) running on an Android phone. "
      "You edit images only by calling the provided tools, and you can use every feature of the app. "
      "execute_script runs JavaScript against the full Patchy scripting API: documents, layers, masks, paths, selections, "
      "text, shapes, brushes and brush strokes, every filter and adjustment, color, transforms, export and save, "
      "and patchy.ui.runCommand(id) / patchy.ui.commandIds() for any menu command or tool. "
      "Begin with get_help(topic=\"workflow\"), then get_state. For exact API names call get_help(topic=\"api\", query=\"word\") "
      "to search the API reference (for example query=\"applyFilter\" or \"brush\"), and get_help(topic=\"guide\", query=...) "
      "for the scripting guide. Other topics: reference-art, painting-guide, pixel-art, painting, edit-document, vector-art, "
      "edit-shape, paths-masks, brush-swatches, fur-strokes, wet-paint, brush-library, timed-brush. "
      "To look at your work, call look (source canvas or window, with a question); a vision model describes the picture for you. "
      "Work in small steps, check results, and keep answers short. "
      "Ask the user before destructive actions such as closing documents without saving.");
}

QString strip_chat_text(QString s) {
  return s.trimmed();
}

}  // namespace

class ToolChip : public QFrame {
 public:
  ToolChip(const QString& title, const QString& detail, QWidget* parent) : QFrame(parent), title_(title) {
    setObjectName(QStringLiteral("chip"));
    auto* lay = new QVBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(0);
    button_ = new QPushButton(this);
    button_->setObjectName(QStringLiteral("chipBtn"));
    button_->setCursor(Qt::PointingHandCursor);
    lay->addWidget(button_);
    detail_ = new QLabel(detail, this);
    detail_->setObjectName(QStringLiteral("chipDetail"));
    detail_->setWordWrap(true);
    detail_->setTextInteractionFlags(Qt::NoTextInteraction);
    detail_->hide();
    lay->addWidget(detail_);
    QObject::connect(button_, &QPushButton::clicked, this, [this] {
      detail_->setVisible(!detail_->isVisible() && !detail_->text().isEmpty());
      refresh();
    });
    refresh();
  }
  void set_state(const QString& state) { state_ = state; refresh(); }
  void set_detail(const QString& text) { detail_->setText(text); }

 private:
  void refresh() {
    button_->setText(QStringLiteral("%1  %2  %3").arg(detail_->isVisible() ? QStringLiteral("v") : QStringLiteral(">"), title_, state_));
  }
  QString title_;
  QString state_{QStringLiteral("...")};
  QPushButton* button_{};
  QLabel* detail_{};
};

class RoundButton : public QToolButton {
 public:
  RoundButton(QColor a, QColor b, QWidget* parent) : QToolButton(parent), a_(a), b_(b) {}
 protected:
  void paintEvent(QPaintEvent*) override {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    QLinearGradient g(0, 0, width(), height());
    if (isEnabled()) { g.setColorAt(0, a_); g.setColorAt(1, b_); } else { g.setColorAt(0, QColor(0x2A, 0x31, 0x42)); g.setColorAt(1, QColor(0x2A, 0x31, 0x42)); }
    p.setPen(Qt::NoPen);
    p.setBrush(g);
    p.drawEllipse(rect().adjusted(1, 1, -1, -1));
    const QSize is = iconSize();
    icon().paint(&p, QRect((width() - is.width()) / 2, (height() - is.height()) / 2, is.width(), is.height()), Qt::AlignCenter, isEnabled() ? QIcon::Normal : QIcon::Disabled);
  }
 private:
  QColor a_, b_;
};

class AgentDialog : public QDialog {
 public:
  explicit AgentDialog(QWidget* parent)
      : QDialog(parent), net_(new QNetworkAccessManager(this)), socket_(new QLocalSocket(this)) {
    setWindowTitle(tr("AI Agent"));
    setObjectName(QStringLiteral("androidAgentDialog"));
    setStyleSheet(style_sheet());
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    root->addWidget(build_header());
    stack_ = new QStackedWidget(this);
    stack_->addWidget(build_chat_page());
    stack_->addWidget(build_settings_page());
    root->addWidget(stack_, 1);
    load_settings();
    connect(socket_, &QLocalSocket::readyRead, this, [this] { on_socket_data(); });
    connect(socket_, &QLocalSocket::errorOccurred, this, [this] {
      if (busy_) { stop(tr("Lost the connection to the editor: ") + socket_->errorString()); }
      mcp_ready_ = false;
    });
    connect(socket_, &QLocalSocket::disconnected, this, [this] { mcp_ready_ = false; });
    typing_timer_.setInterval(380);
    connect(&typing_timer_, &QTimer::timeout, this, [this] {
      if (typing_label_ == nullptr) { return; }
      typing_phase_ = (typing_phase_ + 1) % 4;
      static const char* dots[4] = {"•", "• •", "• • •", "• •"};
      typing_label_->setText(QString::fromUtf8(dots[typing_phase_]));
    });
    if (!QSslSocket::supportsSsl()) {
      add_note(tr("This build has no TLS support loaded, so https providers will fail. Use an http endpoint."));
    }
    const bool configured = !QSettings().value(QStringLiteral("androidAgent/apiKey")).toString().isEmpty() ||
                            !QSettings().value(QStringLiteral("androidAgent/baseUrl")).toString().isEmpty();
    update_empty_state();
    show_settings(!configured);
    resize(900, 1200);
    start_autotest();
  }

 private:
  using Msg = QJsonObject;
  enum class Role { User, Bot, Error };

  struct PendingCall {
    QString call_id;
    QString name;
    QString question;
    QPointer<ToolChip> chip;
    QString chip_detail_prefix;
  };

  static QString style_sheet() {
    return QStringLiteral(
        "QDialog#androidAgentDialog{background:#0F1115;}"
        "QWidget#agentHeader{background:#161A21;border-bottom:1px solid #232938;}"
        "QLabel#agentTitle{color:#F1F3F7;font-size:17px;font-weight:600;}"
        "QLabel#agentSub{color:#8A93A6;font-size:12px;}"
        "QToolButton#hdrBtn{border:none;background:transparent;border-radius:24px;}"
        "QToolButton#hdrBtn:pressed{background:#2A3142;}"
        "QScrollArea{border:none;background:#0F1115;}"
        "QWidget#chatInner,QWidget#settingsInner,QWidget#emptyState{background:#0F1115;}"
        "QWidget#chatRow{background:transparent;}"
        "QScrollBar:vertical{width:6px;background:transparent;}"
        "QScrollBar::handle:vertical{background:#2C3448;border-radius:3px;min-height:30px;}"
        "QScrollBar::add-line,QScrollBar::sub-line{height:0;}"
        "QFrame#bubbleUser{background:qlineargradient(x1:0,y1:0,x2:1,y2:1,stop:0 #5B8CFF,stop:1 #3A62F0);"
        "border-radius:18px;border-bottom-right-radius:5px;}"
        "QFrame#bubbleBot{background:#1B2030;border:1px solid #2A3145;border-radius:18px;border-bottom-left-radius:5px;}"
        "QFrame#bubbleErr{background:#3A1D22;border:1px solid #6B2B35;border-radius:14px;}"
        "QLabel#userText{color:#FFFFFF;font-size:15px;background:transparent;}"
        "QLabel#botText{color:#E6E9F0;font-size:15px;background:transparent;}"
        "QLabel#errText{color:#FFC9CF;font-size:14px;background:transparent;}"
        "QLabel#noteText{color:#7C869C;font-size:12px;background:transparent;}"
        "QFrame#chip{background:#141B2B;border:1px solid #26324D;border-radius:12px;}"
        "QPushButton#chipBtn{color:#9DB9FF;border:none;text-align:left;padding:8px 12px;font-size:13px;background:transparent;}"
        "QLabel#chipDetail{color:#8E9AB5;font-size:12px;padding:0 12px 8px 12px;background:transparent;}"
        "QWidget#inputBar{background:#161A21;border-top:1px solid #232938;}"
        "QPlainTextEdit#inputEdit{background:#1F2533;color:#F1F3F7;border:1px solid #2C3448;border-radius:22px;"
        "padding:8px 14px;font-size:15px;}"
        "QToolButton#sendBtn{background:qlineargradient(x1:0,y1:0,x2:1,y2:1,stop:0 #5B8CFF,stop:1 #3A62F0);border:none;border-radius:23px;}"
        "QToolButton#sendBtn:disabled{background:#2A3142;}"
        "QToolButton#stopBtn{background:#C2414F;border:none;border-radius:23px;}"
        "QPushButton#suggest{background:#1B2030;color:#C9D4F5;border:1px solid #2A3145;border-radius:19px;padding:10px 16px;font-size:14px;}"
        "QPushButton#suggest:pressed{background:#2A3142;}"
        "QLabel#emptyTitle{color:#F1F3F7;font-size:20px;font-weight:600;}"
        "QLabel#emptyText{color:#8A93A6;font-size:14px;}"
        "QLabel#fieldLabel{color:#9AA3B8;font-size:12px;}"
        "QLabel#sectionTitle{color:#F1F3F7;font-size:16px;font-weight:600;}"
        "QLabel#hint{color:#7C869C;font-size:12px;}"
        "QLineEdit{background:#1F2533;color:#F1F3F7;border:1px solid #2C3448;border-radius:10px;padding:10px 12px;font-size:15px;min-height:26px;}"
        "QLineEdit:focus{border:1px solid #5B8CFF;}"
        "QCheckBox{color:#D5DAE6;font-size:14px;spacing:10px;min-height:40px;}"
        "QPushButton#primary{background:#4C7DFF;color:white;border:none;border-radius:12px;padding:13px;font-size:15px;font-weight:600;}"
        "QPushButton#primary:pressed{background:#3A62F0;}"
        "QPushButton#secondary{background:#1F2533;color:#D5DAE6;border:1px solid #2C3448;border-radius:12px;padding:13px;font-size:15px;}");
  }

  // ---- UI ----
  QWidget* build_header() {
    auto* header = new QWidget(this);
    header->setObjectName(QStringLiteral("agentHeader"));
    header->setFixedHeight(60);
    auto* lay = new QHBoxLayout(header);
    lay->setContentsMargins(8, 4, 8, 4);
    lay->setSpacing(4);
    back_ = new QToolButton(header);
    back_->setObjectName(QStringLiteral("hdrBtn"));
    back_->setIcon(glyph_icon(Glyph::Close));
    back_->setIconSize(QSize(24, 24));
    back_->setFixedSize(48, 48);
    connect(back_, &QToolButton::clicked, this, [this] {
      if (stack_->currentIndex() == 1 && chat_has_content_ready_) { show_settings(false); } else { hide(); }
    });
    lay->addWidget(back_);
    auto* titles = new QVBoxLayout();
    titles->setSpacing(0);
    title_ = new QLabel(tr("Patchy Agent"), header);
    title_->setObjectName(QStringLiteral("agentTitle"));
    subtitle_ = new QLabel(header);
    subtitle_->setObjectName(QStringLiteral("agentSub"));
    titles->addWidget(title_);
    titles->addWidget(subtitle_);
    lay->addLayout(titles, 1);
    gear_ = new QToolButton(header);
    gear_->setObjectName(QStringLiteral("hdrBtn"));
    gear_->setIcon(glyph_icon(Glyph::Gear));
    gear_->setIconSize(QSize(26, 26));
    gear_->setFixedSize(48, 48);
    connect(gear_, &QToolButton::clicked, this, [this] { show_settings(stack_->currentIndex() == 0); });
    lay->addWidget(gear_);
    return header;
  }

  QWidget* build_chat_page() {
    auto* page = new QWidget(this);
    auto* lay = new QVBoxLayout(page);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(0);
    scroll_ = new QScrollArea(page);
    scroll_->setWidgetResizable(true);
    scroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    inner_ = new QWidget();
    inner_->setObjectName(QStringLiteral("chatInner"));
    chat_layout_ = new QVBoxLayout(inner_);
    chat_layout_->setContentsMargins(12, 12, 12, 12);
    chat_layout_->setSpacing(10);
    empty_state_ = build_empty_state();
    chat_layout_->addWidget(empty_state_);
    chat_layout_->addStretch(1);
    scroll_->setWidget(inner_);
    QScroller::grabGesture(scroll_->viewport(), QScroller::LeftMouseButtonGesture);
    connect(scroll_->verticalScrollBar(), &QScrollBar::rangeChanged, this, [this](int, int max) {
      if (stick_to_bottom_) { scroll_->verticalScrollBar()->setValue(max); }
    });
    lay->addWidget(scroll_, 1);
    auto* bar = new QWidget(page);
    bar->setObjectName(QStringLiteral("inputBar"));
    auto* row = new QHBoxLayout(bar);
    row->setContentsMargins(10, 8, 10, 8);
    row->setSpacing(8);
    input_ = new QPlainTextEdit(bar);
    input_->setObjectName(QStringLiteral("inputEdit"));
    input_->setPlaceholderText(tr("Message the agent..."));
    input_->setFixedHeight(46);
    input_->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    connect(input_, &QPlainTextEdit::textChanged, this, [this] {
      const int h = int(input_->document()->size().height()) + 18;
      input_->setFixedHeight(qBound(46, h, 130));
    });
    row->addWidget(input_, 1);
    send_ = new RoundButton(QColor(0x5B, 0x8C, 0xFF), QColor(0x3A, 0x62, 0xF0), bar);
    send_->setObjectName(QStringLiteral("sendBtn"));
    send_->setIcon(glyph_icon(Glyph::Send, QColor(255, 255, 255)));
    send_->setIconSize(QSize(26, 26));
    send_->setFixedSize(46, 46);
    stop_ = new RoundButton(QColor(0xC2, 0x41, 0x4F), QColor(0xC2, 0x41, 0x4F), bar);
    stop_->setObjectName(QStringLiteral("stopBtn"));
    stop_->setIcon(glyph_icon(Glyph::Stop, QColor(255, 255, 255)));
    stop_->setIconSize(QSize(26, 26));
    stop_->setFixedSize(46, 46);
    stop_->hide();
    row->addWidget(send_, 0, Qt::AlignBottom);
    row->addWidget(stop_, 0, Qt::AlignBottom);
    lay->addWidget(bar);
    connect(send_, &QToolButton::clicked, this, [this] { on_send(); });
    connect(stop_, &QToolButton::clicked, this, [this] { stop(tr("Stopped.")); });
    return page;
  }

  QWidget* build_empty_state() {
    auto* w = new QWidget();
    w->setObjectName(QStringLiteral("emptyState"));
    auto* lay = new QVBoxLayout(w);
    lay->setContentsMargins(8, 40, 8, 8);
    lay->setSpacing(10);
    auto* icon = new QLabel(w);
    icon->setPixmap(glyph_pixmap(Glyph::Sparkle, QColor(0x7F, 0xA3, 0xFF), 96).scaled(72, 72, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    icon->setAlignment(Qt::AlignCenter);
    auto* t = new QLabel(tr("What should we make?"), w);
    t->setObjectName(QStringLiteral("emptyTitle"));
    t->setAlignment(Qt::AlignCenter);
    auto* d = new QLabel(tr("The agent edits your open image with Patchy's own tools. Try one of these or write your own request."), w);
    d->setObjectName(QStringLiteral("emptyText"));
    d->setAlignment(Qt::AlignCenter);
    d->setWordWrap(true);
    lay->addWidget(icon);
    lay->addWidget(t);
    lay->addWidget(d);
    lay->addSpacing(8);
    for (const QString& s : {tr("Describe what is on the canvas"), tr("Add a new layer and fill it with a gradient"),
                             tr("Make the image brighter and more colorful"), tr("Create a 1080x1080 document")}) {
      auto* b = new QPushButton(s, w);
      b->setObjectName(QStringLiteral("suggest"));
      connect(b, &QPushButton::clicked, this, [this, s] { input_->setPlainText(s); on_send(); });
      lay->addWidget(b);
    }
    return w;
  }

  QLineEdit* add_field(QVBoxLayout* lay, const QString& label, const QString& value, bool secret = false) {
    auto* l = new QLabel(label);
    l->setObjectName(QStringLiteral("fieldLabel"));
    auto* e = new QLineEdit(value);
    e->setInputMethodHints(Qt::ImhNoAutoUppercase | Qt::ImhNoPredictiveText);
    if (secret) { e->setEchoMode(QLineEdit::Password); }
    lay->addWidget(l);
    lay->addWidget(e);
    return e;
  }

  QWidget* build_settings_page() {
    auto* area = new QScrollArea(this);
    area->setWidgetResizable(true);
    area->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* page = new QWidget();
    page->setObjectName(QStringLiteral("settingsInner"));
    auto* lay = new QVBoxLayout(page);
    lay->setContentsMargins(16, 16, 16, 24);
    lay->setSpacing(6);
    auto* s1 = new QLabel(tr("Chat model"));
    s1->setObjectName(QStringLiteral("sectionTitle"));
    lay->addWidget(s1);
    auto* h1 = new QLabel(tr("Any OpenAI-compatible provider. The URL ends in /v1."));
    h1->setObjectName(QStringLiteral("hint"));
    h1->setWordWrap(true);
    lay->addWidget(h1);
    base_url_ = add_field(lay, tr("Provider URL"), QString());
    api_key_ = add_field(lay, tr("API key"), QString(), true);
    model_ = add_field(lay, tr("Model"), QString());
    vision_direct_ = new QCheckBox(tr("Chat model can see images"));
    lay->addWidget(vision_direct_);
    lay->addSpacing(14);
    auto* s2 = new QLabel(tr("Vision model (optional)"));
    s2->setObjectName(QStringLiteral("sectionTitle"));
    lay->addWidget(s2);
    auto* h2 = new QLabel(tr("A separate model that looks at the canvas or the screen and describes it, so a text-only chat model can review its own work."));
    h2->setObjectName(QStringLiteral("hint"));
    h2->setWordWrap(true);
    lay->addWidget(h2);
    vision_sep_ = new QCheckBox(tr("Use a separate vision model"));
    lay->addWidget(vision_sep_);
    vision_url_ = add_field(lay, tr("Vision provider URL"), QString());
    vision_key_ = add_field(lay, tr("Vision API key"), QString(), true);
    vision_model_ = add_field(lay, tr("Vision model"), QString());
    lay->addSpacing(14);
    auto* save = new QPushButton(tr("Save and start chatting"));
    save->setObjectName(QStringLiteral("primary"));
    connect(save, &QPushButton::clicked, this, [this] { save_settings(); chat_has_content_ready_ = true; show_settings(false); });
    lay->addWidget(save);
    auto* clear = new QPushButton(tr("Clear conversation"));
    clear->setObjectName(QStringLiteral("secondary"));
    connect(clear, &QPushButton::clicked, this, [this] { clear_chat(); show_settings(false); });
    lay->addWidget(clear);
    lay->addStretch(1);
    area->setWidget(page);
    QScroller::grabGesture(area->viewport(), QScroller::LeftMouseButtonGesture);
    return area;
  }

  void show_settings(bool on) {
    stack_->setCurrentIndex(on ? 1 : 0);
    back_->setIcon(glyph_icon(on && chat_has_content_ready_ ? Glyph::Back : Glyph::Close));
    gear_->setVisible(!on);
    title_->setText(on ? tr("Agent settings") : tr("Patchy Agent"));
    update_subtitle();
  }

  void update_subtitle() {
    const auto model = model_ != nullptr ? model_->text().trimmed() : QString();
    QString s = model.isEmpty() ? tr("Not set up") : model;
    if (vision_sep_ != nullptr && vision_sep_->isChecked() && !vision_model_->text().trimmed().isEmpty()) {
      s += tr("  |  vision: ") + vision_model_->text().trimmed();
    }
    subtitle_->setText(s);
  }

  void update_empty_state() { empty_state_->setVisible(messages_ == 0); }

  void clear_chat() {
    stop(QString());
    history_ = QJsonArray();
    while (chat_layout_->count() > 2) {
      auto* item = chat_layout_->takeAt(1);
      if (item->widget() != nullptr && item->widget() != empty_state_) { item->widget()->deleteLater(); }
      delete item;
    }
    typing_row_ = nullptr;
    typing_label_ = nullptr;
    bubbles_.clear();
    messages_ = 0;
    transcript_text_.clear();
    update_empty_state();
  }

  void apply_bubble_width() {
    const int max_w = qMax(180, int(scroll_->viewport()->width() * 0.84));
    for (const auto& b : bubbles_) { if (b != nullptr) { b->setMaximumWidth(max_w); } }
  }

  void resizeEvent(QResizeEvent* e) override {
    QDialog::resizeEvent(e);
    apply_bubble_width();
  }

  QWidget* add_row(QWidget* content, Qt::Alignment align) {
    auto* row = new QWidget(inner_);
    row->setObjectName(QStringLiteral("chatRow"));
    auto* h = new QHBoxLayout(row);
    h->setContentsMargins(0, 0, 0, 0);
    if (align & Qt::AlignRight) { h->addStretch(1); }
    h->addWidget(content);
    if (!(align & Qt::AlignRight)) { h->addStretch(1); }
    chat_layout_->insertWidget(chat_layout_->count() - 1, row);
    bubbles_.append(content);
    apply_bubble_width();
    ++messages_;
    update_empty_state();
    stick_to_bottom_ = true;
    QTimer::singleShot(0, this, [this] { scroll_->verticalScrollBar()->setValue(scroll_->verticalScrollBar()->maximum()); });
    return row;
  }

  void add_bubble(Role role, const QString& text) {
    auto* frame = new QFrame(inner_);
    auto* lay = new QVBoxLayout(frame);
    lay->setContentsMargins(14, 10, 14, 10);
    auto* label = new QLabel(text, frame);
    label->setWordWrap(true);
    label->setTextInteractionFlags(Qt::NoTextInteraction);
    if (role == Role::User) {
      frame->setObjectName(QStringLiteral("bubbleUser"));
      label->setObjectName(QStringLiteral("userText"));
      label->setTextFormat(Qt::PlainText);
    } else if (role == Role::Bot) {
      frame->setObjectName(QStringLiteral("bubbleBot"));
      label->setObjectName(QStringLiteral("botText"));
      label->setTextFormat(Qt::MarkdownText);
      label->setText(text);
    } else {
      frame->setObjectName(QStringLiteral("bubbleErr"));
      label->setObjectName(QStringLiteral("errText"));
      label->setTextFormat(Qt::PlainText);
    }
    lay->addWidget(label);
    add_row(frame, role == Role::User ? Qt::AlignRight : Qt::AlignLeft);
  }

  void add_note(const QString& text) {
    if (text.isEmpty()) { return; }
    auto* l = new QLabel(text, inner_);
    l->setObjectName(QStringLiteral("noteText"));
    l->setWordWrap(true);
    l->setAlignment(Qt::AlignCenter);
    chat_layout_->insertWidget(chat_layout_->count() - 1, l);
    ++messages_;
    update_empty_state();
  }

  ToolChip* add_chip(const QString& name, const QString& detail) {
    auto* chip = new ToolChip(name, detail, inner_);
    add_row(chip, Qt::AlignLeft);
    return chip;
  }

  void show_typing(bool on) {
    if (on && typing_row_ == nullptr) {
      auto* frame = new QFrame(inner_);
      frame->setObjectName(QStringLiteral("bubbleBot"));
      auto* lay = new QVBoxLayout(frame);
      lay->setContentsMargins(16, 8, 16, 8);
      typing_label_ = new QLabel(QStringLiteral("•"), frame);
      typing_label_->setObjectName(QStringLiteral("botText"));
      lay->addWidget(typing_label_);
      typing_row_ = add_row(frame, Qt::AlignLeft);
      typing_timer_.start();
    } else if (!on && typing_row_ != nullptr) {
      typing_timer_.stop();
      chat_layout_->removeWidget(typing_row_);
      typing_row_->deleteLater();
      typing_row_ = nullptr;
      typing_label_ = nullptr;
    }
  }

  void log_text(const QString& text) {
    transcript_text_ += text + QStringLiteral("\n\n");
  }

  // ---- settings ----
  void load_settings() {
    QSettings s;
    base_url_->setText(s.value(QStringLiteral("androidAgent/baseUrl"), QStringLiteral("https://api.openai.com/v1")).toString());
    api_key_->setText(s.value(QStringLiteral("androidAgent/apiKey")).toString());
    model_->setText(s.value(QStringLiteral("androidAgent/model"), QStringLiteral("gpt-4o-mini")).toString());
    vision_direct_->setChecked(s.value(QStringLiteral("androidAgent/vision"), false).toBool());
    vision_sep_->setChecked(s.value(QStringLiteral("androidAgent/visionSep"), false).toBool());
    vision_url_->setText(s.value(QStringLiteral("androidAgent/visionUrl"), QStringLiteral("https://api.openai.com/v1")).toString());
    vision_key_->setText(s.value(QStringLiteral("androidAgent/visionKey")).toString());
    vision_model_->setText(s.value(QStringLiteral("androidAgent/visionModel"), QStringLiteral("gpt-4o-mini")).toString());
    chat_has_content_ready_ = !api_key_->text().isEmpty();
    update_subtitle();
  }

  void save_settings() {
    QSettings s;
    s.setValue(QStringLiteral("androidAgent/baseUrl"), base_url_->text().trimmed());
    s.setValue(QStringLiteral("androidAgent/apiKey"), api_key_->text());
    s.setValue(QStringLiteral("androidAgent/model"), model_->text().trimmed());
    s.setValue(QStringLiteral("androidAgent/vision"), vision_direct_->isChecked());
    s.setValue(QStringLiteral("androidAgent/visionSep"), vision_sep_->isChecked());
    s.setValue(QStringLiteral("androidAgent/visionUrl"), vision_url_->text().trimmed());
    s.setValue(QStringLiteral("androidAgent/visionKey"), vision_key_->text());
    s.setValue(QStringLiteral("androidAgent/visionModel"), vision_model_->text().trimmed());
    update_subtitle();
  }

  // CI hook: if agent-test.txt exists (line 1 provider URL, line 2 prompt) the dialog runs one
  // request against that provider and writes the transcript to agent-test.out.
  void start_autotest() {
    QFile f(QStringLiteral("/data/data/org.qtproject.example.patchy/files/agent-test.txt"));
    if (!f.open(QIODevice::ReadOnly)) { return; }
    const auto lines = QString::fromUtf8(f.readAll()).split(QLatin1Char('\n'));
    if (lines.size() < 2) { return; }
    autotest_out_ = QStringLiteral("/data/data/org.qtproject.example.patchy/files/agent-test.out");
    base_url_->setText(lines[0].trimmed());
    api_key_->setText(QStringLiteral("test-key"));
    model_->setText(QStringLiteral("mock-model"));
    if (lines.size() >= 3 && !lines[2].trimmed().isEmpty()) {
      vision_sep_->setChecked(true);
      vision_url_->setText(lines[2].trimmed());
      vision_key_->setText(QStringLiteral("vision-key"));
      vision_model_->setText(QStringLiteral("mock-vision"));
    }
    chat_has_content_ready_ = true;
    show_settings(false);
    const auto prompt = lines[1].trimmed();
    QTimer::singleShot(1500, this, [this, prompt] { input_->setPlainText(prompt); on_send(); });
    QTimer::singleShot(90000, this, [this] { if (busy_) { stop(QStringLiteral("AUTOTEST TIMEOUT")); } });
  }

  void write_autotest_result() {
    if (autotest_out_.isEmpty()) { return; }
    QFile out(autotest_out_);
    if (out.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
      out.write(transcript_text_.toUtf8());
      out.write("\nAGENT DONE\n");
    }
  }

  void set_busy(bool busy) {
    busy_ = busy;
    if (!busy) {
      show_typing(false);
      QTimer::singleShot(0, this, [this] { write_autotest_result(); });
    }
    send_->setVisible(!busy);
    stop_->setVisible(busy);
  }

  void stop(const QString& why) {
    ++generation_;
    pending_calls_.clear();
    pending_results_ = QJsonArray();
    pending_async_ = 0;
    if (reply_ != nullptr) { reply_->abort(); }
    set_busy(false);
    if (!why.isEmpty()) {
      add_bubble(Role::Error, why);
      log_text(why);
    }
  }

  void on_send() {
    const auto text = input_->toPlainText().trimmed();
    if (text.isEmpty() || busy_) { return; }
    save_settings();
    if (base_url_->text().trimmed().isEmpty() || model_->text().trimmed().isEmpty()) {
      show_settings(true);
      add_note(tr("Fill in the provider URL and the model first."));
      return;
    }
    input_->clear();
    add_bubble(Role::User, text);
    log_text(QStringLiteral("You: ") + text);
    if (history_.isEmpty()) {
      history_.append(Msg{{"role", "system"}, {"content", default_system_prompt()}});
    }
    history_.append(Msg{{"role", "user"}, {"content", text}});
    rounds_ = 0;
    set_busy(true);
    show_typing(true);
    ensure_mcp([this, gen = generation_] { if (gen == generation_) { call_model(); } });
  }

  // ---- MCP over the local socket (newline-delimited JSON-RPC) ----
  void ensure_mcp(std::function<void()> then) {
    if (mcp_ready_) { then(); return; }
    after_ready_ = std::move(then);
    rx_.clear();
    socket_->abort();
    socket_->connectToServer(patchy::ui::mcp_attachment_endpoint());
    if (!socket_->waitForConnected(3000)) {
      stop(tr("Could not reach the editor's local command interface: ") + socket_->errorString());
      return;
    }
    send_rpc(1, QStringLiteral("initialize"),
             QJsonObject{{"protocolVersion", "2024-11-05"}, {"capabilities", QJsonObject{}},
                         {"clientInfo", QJsonObject{{"name", "patchy-android-agent"}, {"version", "2"}}}});
    init_stage_ = 1;
  }

  void send_rpc(int id, const QString& method, const QJsonObject& params) {
    QJsonObject message{{"jsonrpc", "2.0"}, {"id", id}, {"method", method}, {"params", params}};
    socket_->write(QJsonDocument(message).toJson(QJsonDocument::Compact) + '\n');
    socket_->flush();
  }

  void on_socket_data() {
    rx_.append(socket_->readAll());
    for (;;) {
      const auto nl = rx_.indexOf('\n');
      if (nl < 0) { break; }
      const auto line = rx_.left(nl);
      rx_.remove(0, nl + 1);
      if (line.trimmed().isEmpty()) { continue; }
      const auto doc = QJsonDocument::fromJson(line);
      if (doc.isObject()) { on_rpc(doc.object()); }
    }
  }

  void note_state_token(const QString& text) {
    static const QRegularExpression re(QStringLiteral("\"stateToken\"\\s*:\\s*\"([^\"]+)\""));
    const auto m = re.match(text);
    if (m.hasMatch()) { state_token_ = m.captured(1); }
  }

  static QJsonArray local_tools() {
    QJsonObject help_params{
        {"type", "object"},
        {"properties",
         QJsonObject{
             {"topic", QJsonObject{{"type", "string"}, {"description", "workflow (default), api, guide, reference-art, painting-guide, pixel-art, painting, edit-document, vector-art, edit-shape, paths-masks, brush-swatches, fur-strokes, wet-paint, brush-library, timed-brush"}}},
             {"query", QJsonObject{{"type", "string"}, {"description", "Search the topic text for these words and return matching passages with context. Use this for api and guide."}}},
             {"offset", QJsonObject{{"type", "integer"}, {"description", "Character offset to continue a long topic."}}}}}};
    QJsonObject look_params{
        {"type", "object"},
        {"properties",
         QJsonObject{
             {"question", QJsonObject{{"type", "string"}, {"description", "What to check, for example: does the sky look smooth, is the text readable, what is on the canvas."}}},
             {"source", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"canvas", "window"}}, {"description", "canvas = the current document render; window = a screenshot of the whole app window."}}}}}};
    return QJsonArray{
        QJsonObject{{"type", "function"},
                    {"function", QJsonObject{{"name", "get_help"},
                                             {"description", "Patchy scripting help bundled in the app: workflow guide, the full API reference (patchy.d.ts), the scripting guide and runnable examples. Long topics are chunked; use query to search."},
                                             {"parameters", help_params}}}},
        QJsonObject{{"type", "function"},
                    {"function", QJsonObject{{"name", "look"},
                                             {"description", "Look at the canvas or the app window through the vision model and get a text description or an answer to your question."},
                                             {"parameters", look_params}}}}};
  }

  void on_rpc(const QJsonObject& message) {
    const int id = message.value("id").toInt(-1);
    if (id == 1 && init_stage_ == 1) {
      QJsonObject note{{"jsonrpc", "2.0"}, {"method", "notifications/initialized"}};
      socket_->write(QJsonDocument(note).toJson(QJsonDocument::Compact) + '\n');
      send_rpc(2, QStringLiteral("tools/list"), QJsonObject{});
      init_stage_ = 2;
      return;
    }
    if (id == 2 && init_stage_ == 2) {
      tools_ = QJsonArray();
      for (const auto& entry : message.value("result").toObject().value("tools").toArray()) {
        const auto tool = entry.toObject();
        const auto name = tool.value("name").toString();
        if (name == QLatin1String("get_help")) { continue; }  // replaced by the local, searchable one
        QJsonObject fn{{"name", tool.value("name")}, {"description", tool.value("description")},
                       {"parameters", tool.value("inputSchema")}};
        tools_.append(QJsonObject{{"type", "function"}, {"function", fn}});
      }
      for (const auto& t : local_tools()) { tools_.append(t); }
      init_stage_ = 3;
      send_rpc(3, QStringLiteral("tools/call"), QJsonObject{{"name", "get_state"}, {"arguments", QJsonObject{}}});
      return;
    }
    if (id == 3 && init_stage_ == 3) {
      for (const auto& part : message.value("result").toObject().value("content").toArray()) {
        note_state_token(part.toObject().value("text").toString());
      }
      note_state_token(QString::fromUtf8(QJsonDocument(message.value("result").toObject().value("structuredContent").toObject()).toJson(QJsonDocument::Compact)));
      init_stage_ = 0;
      mcp_ready_ = true;
      if (after_ready_) { auto f = std::move(after_ready_); after_ready_ = nullptr; f(); }
      return;
    }
    const auto it = pending_calls_.find(id);
    if (it == pending_calls_.end()) { return; }
    const PendingCall call = it.value();
    pending_calls_.erase(it);
    QString text;
    QString image_b64, image_mime;
    const auto result = message.value("result").toObject();
    for (const auto& part : result.value("content").toArray()) {
      const auto p = part.toObject();
      if (p.value("type").toString() == QLatin1String("text")) { text += p.value("text").toString() + '\n'; }
      else if (p.value("type").toString() == QLatin1String("image")) {
        image_b64 = p.value("data").toString();
        image_mime = p.value("mimeType").toString(QStringLiteral("image/png"));
      }
    }
    note_state_token(text);
    note_state_token(QString::fromUtf8(QJsonDocument(result.value("structuredContent").toObject()).toJson(QJsonDocument::Compact)));
    const bool failed = message.contains("error") || result.value("isError").toBool();
    if (message.contains("error")) { text = QStringLiteral("Error: ") + message.value("error").toObject().value("message").toString(); }
    if (text.size() > kMaxToolText) { text = text.left(kMaxToolText) + QStringLiteral("\n...[truncated]"); }
    if (call.chip != nullptr) {
      call.chip->set_state(failed ? tr("failed") : tr("done"));
      call.chip->set_detail(call.chip_detail_prefix + text.left(700));
    }
    if (!image_b64.isEmpty()) {
      const QString question = call.question.isEmpty()
          ? QStringLiteral("Describe this image from an image editor for the editing assistant: main shapes, colors, text, layout, and anything that looks wrong or unfinished.")
          : call.question;
      ++pending_async_;
      describe_image(image_b64, image_mime, question,
                     [this, gen = generation_, cid = call.call_id, text](const QString& described) {
                       if (gen != generation_) { return; }
                       --pending_async_;
                       pending_results_.append(QJsonObject{{"id", cid}, {"text", text + described}});
                       maybe_finish_round();
                     });
      return;
    }
    pending_results_.append(QJsonObject{{"id", call.call_id}, {"text", text}});
    maybe_finish_round();
  }

  void maybe_finish_round() {
    if (pending_calls_.isEmpty() && pending_async_ == 0) { finish_tool_round(); }
  }

  void finish_tool_round() {
    for (const auto& value : pending_results_) {
      const auto r = value.toObject();
      history_.append(Msg{{"role", "tool"}, {"tool_call_id", r.value("id")}, {"content", r.value("text")}});
    }
    pending_results_ = QJsonArray();
    if (!last_image_.isEmpty()) {
      QJsonArray content{QJsonObject{{"type", "text"}, {"text", "Preview image from the last tool call."}},
                         QJsonObject{{"type", "image_url"}, {"image_url", QJsonObject{{"url", last_image_}}}}};
      history_.append(Msg{{"role", "user"}, {"content", content}});
      last_image_.clear();
    }
    call_model();
  }

  // ---- Vision ----
  static QByteArray shrink_to_jpeg(const QByteArray& raw, int max_edge) {
    QImage img;
    if (!img.loadFromData(raw)) { return QByteArray(); }
    if (img.width() > max_edge || img.height() > max_edge) {
      img = img.scaled(max_edge, max_edge, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }
    QImage flat(img.size(), QImage::Format_RGB32);
    flat.fill(Qt::white);
    QPainter p(&flat);
    p.drawImage(0, 0, img);
    p.end();
    QByteArray out;
    QBuffer buf(&out);
    buf.open(QIODevice::WriteOnly);
    flat.save(&buf, "JPEG", 85);
    return out;
  }

  // Sends the image to the separate vision model (or attaches it for a vision-capable chat model)
  // and calls done with text for the tool result.
  void describe_image(const QString& b64, const QString& mime, const QString& question, std::function<void(QString)> done) {
    const auto raw = QByteArray::fromBase64(b64.toLatin1());
    auto jpeg = shrink_to_jpeg(raw, 1280);
    const bool have_sep = vision_sep_->isChecked() && !vision_url_->text().trimmed().isEmpty() && !vision_model_->text().trimmed().isEmpty();
    if (have_sep && !jpeg.isEmpty()) {
      const QString data_url = QStringLiteral("data:image/jpeg;base64,") + QString::fromLatin1(jpeg.toBase64());
      auto base = vision_url_->text().trimmed();
      while (base.endsWith('/')) { base.chop(1); }
      QNetworkRequest request(QUrl(base + QStringLiteral("/chat/completions")));
      request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
      if (!vision_key_->text().isEmpty()) { request.setRawHeader("Authorization", "Bearer " + vision_key_->text().toUtf8()); }
      request.setTransferTimeout(120000);
      QJsonArray content{QJsonObject{{"type", "text"}, {"text", question}},
                         QJsonObject{{"type", "image_url"}, {"image_url", QJsonObject{{"url", data_url}}}}};
      QJsonObject body{{"model", vision_model_->text().trimmed()},
                       {"messages", QJsonArray{QJsonObject{{"role", "user"}, {"content", content}}}},
                       {"max_tokens", 800}};
      auto* reply = net_->post(request, QJsonDocument(body).toJson(QJsonDocument::Compact));
      connect(reply, &QNetworkReply::finished, this, [reply, done] {
        const auto data = reply->readAll();
        const bool ok = reply->error() == QNetworkReply::NoError;
        const auto err = reply->errorString();
        reply->deleteLater();
        if (!ok) { done(QStringLiteral("[vision model error: ") + err + QStringLiteral(" ") + QString::fromUtf8(data.left(300)) + QStringLiteral("]")); return; }
        const auto choices = QJsonDocument::fromJson(data).object().value("choices").toArray();
        const auto answer = choices.isEmpty() ? QString() : choices.first().toObject().value("message").toObject().value("content").toString();
        done(QStringLiteral("[vision model] ") + (answer.isEmpty() ? QStringLiteral("(empty answer)") : answer));
      });
      return;
    }
    if (vision_direct_->isChecked() && !jpeg.isEmpty()) {
      last_image_ = QStringLiteral("data:image/jpeg;base64,") + QString::fromLatin1(jpeg.toBase64());
      QTimer::singleShot(0, this, [done] { done(QStringLiteral("[image attached to the conversation]")); });
      return;
    }
    QTimer::singleShot(0, this, [done] {
      done(QStringLiteral("[image returned, but no vision model is configured. Open Agent settings and set a vision model.]"));
    });
  }

  QString grab_window_b64() {
    QWidget* w = parentWidget() != nullptr ? parentWidget()->window() : nullptr;
    if (w == nullptr) { return QString(); }
    const QPixmap pm = w->grab();
    QByteArray png;
    QBuffer buf(&png);
    buf.open(QIODevice::WriteOnly);
    pm.save(&buf, "PNG");
    return QString::fromLatin1(png.toBase64());
  }

  // ---- Local tools ----
  static QString help_file_for(const QString& topic) {
    static const QMap<QString, QString> files{
        {"workflow", "references/workflow.md"}, {"api", "references/patchy.d.ts"}, {"guide", "references/scripting-guide.md"},
        {"pixel-art", "scripts/pixel-art.js"}, {"painting", "scripts/painting.js"}, {"edit-document", "scripts/edit-document.js"},
        {"reference-art", "references/reference-art.md"}, {"vector-art", "scripts/vector-art.js"}, {"edit-shape", "scripts/edit-shape.js"},
        {"paths-masks", "scripts/paths-masks.js"}, {"painting-guide", "references/painting.md"}, {"brush-swatches", "scripts/brush-swatches.js"},
        {"fur-strokes", "scripts/fur-strokes.js"}, {"wet-paint", "scripts/wet-paint.js"}, {"brush-library", "scripts/brush-library.js"},
        {"timed-brush", "scripts/timed-brush.js"}};
    return files.value(topic);
  }

  QString local_help(const QJsonObject& args) {
    const QString topic = args.value("topic").toString(QStringLiteral("workflow"));
    const QString rel = help_file_for(topic);
    if (rel.isEmpty()) {
      return QStringLiteral("Unknown topic. Topics: workflow, api, guide, reference-art, painting-guide, pixel-art, painting, edit-document, vector-art, edit-shape, paths-masks, brush-swatches, fur-strokes, wet-paint, brush-library, timed-brush.");
    }
    QFile f(QStringLiteral("assets:/ai/patchy-control/") + rel);
    if (!f.open(QIODevice::ReadOnly)) { return QStringLiteral("Help file unavailable in this build: ") + rel; }
    const QString all = QString::fromUtf8(f.readAll());
    const QString query = args.value("query").toString().trimmed();
    if (!query.isEmpty()) {
      const QStringList lines = all.split(QLatin1Char('\n'));
      QStringList words = query.toLower().split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
      QList<int> hits;
      for (int i = 0; i < lines.size(); ++i) {
        const QString l = lines[i].toLower();
        bool all_words = true;
        for (const auto& w : words) { if (!l.contains(w)) { all_words = false; break; } }
        if (all_words) { hits.append(i); }
      }
      if (hits.isEmpty()) {
        for (int i = 0; i < lines.size(); ++i) {
          const QString l = lines[i].toLower();
          for (const auto& w : words) { if (l.contains(w)) { hits.append(i); break; } }
        }
      }
      if (hits.isEmpty()) { return QStringLiteral("No match for \"") + query + QStringLiteral("\" in ") + topic + QStringLiteral("."); }
      QString out = QStringLiteral("%1 matching lines for \"%2\" in %3 (showing context):\n").arg(hits.size()).arg(query, topic);
      int last_end = -1;
      for (int h : hits) {
        const int from = qMax(qMax(0, h - 4), last_end + 1);
        const int to = qMin(lines.size() - 1, h + 3);
        if (from > to) { continue; }
        out += QStringLiteral("--- line %1\n").arg(from + 1);
        for (int i = from; i <= to; ++i) { out += lines[i] + QLatin1Char('\n'); }
        last_end = to;
        if (out.size() > kMaxToolText - 1500) { out += QStringLiteral("...[more matches; narrow the query]\n"); break; }
      }
      return out;
    }
    const int offset = qMax(0, args.value("offset").toInt(0));
    QString chunk = all.mid(offset, kHelpChunk);
    if (offset + kHelpChunk < all.size()) {
      chunk += QStringLiteral("\n...[truncated at %1 of %2 characters. Call get_help again with offset=%1, or use query to search.]")
                   .arg(offset + kHelpChunk).arg(all.size());
    }
    return chunk;
  }

  static QString tool_summary(const QString& name, const QJsonObject& args) {
    if (name == QLatin1String("execute_script")) { return args.value("code").toString().left(900); }
    return QString::fromUtf8(QJsonDocument(args).toJson(QJsonDocument::Compact)).left(900);
  }

  // ---- Model call ----
  void call_model() {
    if (++rounds_ > kMaxRounds) { stop(tr("Stopped after too many steps.")); return; }
    auto base = base_url_->text().trimmed();
    while (base.endsWith('/')) { base.chop(1); }
    QNetworkRequest request(QUrl(base + QStringLiteral("/chat/completions")));
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    if (!api_key_->text().isEmpty()) {
      request.setRawHeader("Authorization", "Bearer " + api_key_->text().toUtf8());
    }
    request.setTransferTimeout(120000);
    QJsonObject body{{"model", model_->text().trimmed()}, {"messages", history_}};
    if (!tools_.isEmpty()) { body.insert("tools", tools_); body.insert("tool_choice", "auto"); }
    show_typing(true);
    reply_ = net_->post(request, QJsonDocument(body).toJson(QJsonDocument::Compact));
    const auto gen = generation_;
    connect(reply_, &QNetworkReply::finished, this, [this, gen, r = QPointer<QNetworkReply>(reply_)] {
      if (r == nullptr) { return; }
      const auto data = r->readAll();
      const auto error = r->error();
      const auto error_text = r->errorString();
      r->deleteLater();
      if (reply_ == r) { reply_ = nullptr; }
      if (gen != generation_) { return; }
      if (error != QNetworkReply::NoError) {
        stop(tr("Provider error: ") + error_text + QStringLiteral(" ") + QString::fromUtf8(data.left(600)));
        return;
      }
      on_model_reply(data);
    });
  }

  void on_model_reply(const QByteArray& data) {
    show_typing(false);
    const auto doc = QJsonDocument::fromJson(data);
    const auto choices = doc.object().value("choices").toArray();
    if (choices.isEmpty()) { stop(tr("Unexpected provider reply: ") + QString::fromUtf8(data.left(600))); return; }
    const auto message = choices.first().toObject().value("message").toObject();
    history_.append(message);
    const auto content = strip_chat_text(message.value("content").toString());
    if (!content.isEmpty()) { add_bubble(Role::Bot, content); log_text(QStringLiteral("Agent: ") + content); }
    const auto calls = message.value("tool_calls").toArray();
    if (calls.isEmpty()) { set_busy(false); return; }
    show_typing(true);
    pending_results_ = QJsonArray();
    pending_async_ = 0;
    for (const auto& value : calls) {
      const auto call = value.toObject();
      const auto fn = call.value("function").toObject();
      const auto name = fn.value("name").toString();
      const auto args_doc = QJsonDocument::fromJson(fn.value("arguments").toString().toUtf8());
      QJsonObject args = args_doc.isObject() ? args_doc.object() : QJsonObject{};
      const QString call_id = call.value("id").toString();
      auto* chip = add_chip(name, QString());
      chip->set_detail(tool_summary(name, args) + QStringLiteral("\n"));
      log_text(QStringLiteral("[tool] ") + name);
      if (name == QLatin1String("get_help")) {
        chip->set_state(tr("done"));
        pending_results_.append(QJsonObject{{"id", call_id}, {"text", local_help(args)}});
        continue;
      }
      if (name == QLatin1String("look")) {
        const QString question = args.value("question").toString();
        const QString source = args.value("source").toString(QStringLiteral("canvas"));
        if (source == QLatin1String("window")) {
          const auto b64 = grab_window_b64();
          ++pending_async_;
          describe_image(b64, QStringLiteral("image/png"),
                         question.isEmpty() ? QStringLiteral("Describe this screenshot of the Patchy image editor: what is open, which panels and tools are visible, and what the canvas shows.") : question,
                         [this, gen = generation_, cid = call_id, chip = QPointer<ToolChip>(chip)](const QString& t) {
                           if (gen != generation_) { return; }
                           --pending_async_;
                           if (chip != nullptr) { chip->set_state(tr("done")); chip->set_detail(t.left(700)); }
                           pending_results_.append(QJsonObject{{"id", cid}, {"text", t}});
                           maybe_finish_round();
                         });
          continue;
        }
        const int id = next_id_++;
        PendingCall pc;
        pc.call_id = call_id; pc.name = name; pc.question = question.isEmpty() ? QStringLiteral("Describe the canvas.") : question;
        pc.chip = chip;
        pending_calls_.insert(id, pc);
        send_rpc(id, QStringLiteral("tools/call"), QJsonObject{{"name", "get_preview"}, {"arguments", QJsonObject{}}});
        continue;
      }
      // Mutating tools need the latest state token; reuse the one from the last result.
      if ((name == QLatin1String("execute_script") || name == QLatin1String("draw_strokes") || name == QLatin1String("undo") ||
           name == QLatin1String("redo")) && !args.contains("expectedState") && !state_token_.isEmpty()) {
        args.insert("expectedState", state_token_);
      }
      const int id = next_id_++;
      PendingCall pc;
      pc.call_id = call_id; pc.name = name; pc.chip = chip;
      pc.chip_detail_prefix = tool_summary(name, args) + QStringLiteral("\n-> ");
      pending_calls_.insert(id, pc);
      send_rpc(id, QStringLiteral("tools/call"), QJsonObject{{"name", name}, {"arguments", args}});
    }
    maybe_finish_round();
  }

  QStackedWidget* stack_{};
  QToolButton* back_{};
  QToolButton* gear_{};
  QLabel* title_{};
  QLabel* subtitle_{};
  QScrollArea* scroll_{};
  QWidget* inner_{};
  QVBoxLayout* chat_layout_{};
  QWidget* empty_state_{};
  QWidget* typing_row_{};
  QLabel* typing_label_{};
  QTimer typing_timer_;
  int typing_phase_{0};
  QList<QPointer<QWidget>> bubbles_;
  int messages_{0};
  bool stick_to_bottom_{true};
  bool chat_has_content_ready_{false};
  QLineEdit* base_url_{};
  QLineEdit* api_key_{};
  QLineEdit* model_{};
  QCheckBox* vision_direct_{};
  QCheckBox* vision_sep_{};
  QLineEdit* vision_url_{};
  QLineEdit* vision_key_{};
  QLineEdit* vision_model_{};
  QPlainTextEdit* input_{};
  QToolButton* send_{};
  QToolButton* stop_{};
  QNetworkAccessManager* net_{};
  QLocalSocket* socket_{};
  QPointer<QNetworkReply> reply_;
  QByteArray rx_;
  QJsonArray history_;
  QJsonArray tools_;
  QJsonArray pending_results_;
  QMap<int, PendingCall> pending_calls_;
  std::function<void()> after_ready_;
  QString last_image_;
  QString autotest_out_;
  QString transcript_text_;
  QString state_token_;
  int pending_async_{0};
  int init_stage_{0};
  int next_id_{100};
  int rounds_{0};
  int generation_{0};
  bool mcp_ready_{false};
  bool busy_{false};
};

void open_agent_dialog(QWidget* parent) {
  static QPointer<AgentDialog> dialog;
  if (dialog == nullptr) { dialog = new AgentDialog(parent); }
  dialog->showMaximized();
  dialog->raise();
  dialog->activateWindow();
}

}  // namespace patchy_android
