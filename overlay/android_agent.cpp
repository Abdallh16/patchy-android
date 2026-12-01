// Patchy Android: in-app AI agent with a custom provider (any OpenAI-compatible
// /chat/completions endpoint: base URL + API key + model). The agent edits through
// Patchy's own MCP tool surface: it connects to the app's local MCP attachment socket
// (the same interface desktop AI clients use) and exposes those tools to the model.
#include "ui/main_window.hpp"
#include "ui/mcp_attachment.hpp"

#include <QCheckBox>
#include <QFile>
#include <QTimer>
#include <QMap>
#include <functional>
#include <QDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QLocalSocket>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QSettings>
#include <QSslSocket>
#include <QUrl>
#include <QVBoxLayout>

namespace patchy_android {
namespace {

constexpr int kMaxRounds = 40;
constexpr int kMaxToolText = 24000;

QString default_system_prompt() {
  return QStringLiteral(
      "You are the built-in assistant of Patchy, a layered image editor (PSD-compatible) running on an Android phone. "
      "You edit images only by calling the provided tools. Start by calling get_help with topic workflow, then get_state. "
      "Work in small steps, check results with get_preview, and keep answers short. "
      "Ask the user before destructive actions such as closing documents without saving.");
}

class AgentDialog : public QDialog {
 public:
  explicit AgentDialog(QWidget* parent) : QDialog(parent), net_(new QNetworkAccessManager(this)), socket_(new QLocalSocket(this)) {
    setWindowTitle(tr("AI Agent"));
    setObjectName(QStringLiteral("androidAgentDialog"));
    auto* root = new QVBoxLayout(this);
    QSettings settings;
    base_url_ = new QLineEdit(settings.value(QStringLiteral("androidAgent/baseUrl"), QStringLiteral("https://api.openai.com/v1")).toString());
    api_key_ = new QLineEdit(settings.value(QStringLiteral("androidAgent/apiKey")).toString());
    api_key_->setEchoMode(QLineEdit::Password);
    model_ = new QLineEdit(settings.value(QStringLiteral("androidAgent/model"), QStringLiteral("gpt-4o-mini")).toString());
    vision_ = new QCheckBox(tr("Model can see images (send previews)"));
    vision_->setChecked(settings.value(QStringLiteral("androidAgent/vision"), false).toBool());
    auto* form = new QFormLayout();
    form->addRow(tr("Provider URL"), base_url_);
    form->addRow(tr("API key"), api_key_);
    form->addRow(tr("Model"), model_);
    form->addRow(QString(), vision_);
    root->addLayout(form);
    transcript_ = new QPlainTextEdit();
    transcript_->setReadOnly(true);
    root->addWidget(transcript_, 1);
    input_ = new QLineEdit();
    input_->setPlaceholderText(tr("Ask the agent to edit the image..."));
    send_ = new QPushButton(tr("Send"));
    stop_ = new QPushButton(tr("Stop"));
    stop_->setEnabled(false);
    auto* row = new QHBoxLayout();
    row->addWidget(input_, 1);
    row->addWidget(send_);
    row->addWidget(stop_);
    root->addLayout(row);
    connect(send_, &QPushButton::clicked, this, [this] { on_send(); });
    connect(input_, &QLineEdit::returnPressed, this, [this] { on_send(); });
    connect(stop_, &QPushButton::clicked, this, [this] { stop(QStringLiteral("Stopped.")); });
    connect(socket_, &QLocalSocket::readyRead, this, [this] { on_socket_data(); });
    connect(socket_, &QLocalSocket::errorOccurred, this, [this] {
      if (busy_) { stop(QStringLiteral("Lost the connection to the editor: ") + socket_->errorString()); }
      mcp_ready_ = false;
    });
    connect(socket_, &QLocalSocket::disconnected, this, [this] { mcp_ready_ = false; });
    if (!QSslSocket::supportsSsl()) {
      log(QStringLiteral("Note: this build has no TLS support loaded, so https providers will fail. Use an http endpoint or report it."));
    }
    log(QStringLiteral("Set the provider URL (OpenAI-compatible, ending in /v1), your API key and the model name, then write a request."));
    resize(900, 1200);
    start_autotest();
  }

 private:
  using Msg = QJsonObject;

  void log(const QString& text) {
    transcript_->appendPlainText(text);
    transcript_->appendPlainText(QString());
  }

  void save_settings() {
    QSettings settings;
    settings.setValue(QStringLiteral("androidAgent/baseUrl"), base_url_->text().trimmed());
    settings.setValue(QStringLiteral("androidAgent/apiKey"), api_key_->text());
    settings.setValue(QStringLiteral("androidAgent/model"), model_->text().trimmed());
    settings.setValue(QStringLiteral("androidAgent/vision"), vision_->isChecked());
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
    const auto prompt = lines[1].trimmed();
    QTimer::singleShot(1500, this, [this, prompt] { input_->setText(prompt); on_send(); });
    QTimer::singleShot(90000, this, [this] { if (busy_) { stop(QStringLiteral("AUTOTEST TIMEOUT")); } });
  }

  void write_autotest_result() {
    if (autotest_out_.isEmpty()) { return; }
    QFile out(autotest_out_);
    if (out.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
      out.write(transcript_->toPlainText().toUtf8());
      out.write("\nAGENT DONE\n");
    }
  }

  void set_busy(bool busy) {
    busy_ = busy;
    if (!busy) { QTimer::singleShot(0, this, [this] { write_autotest_result(); }); }
    send_->setEnabled(!busy);
    stop_->setEnabled(busy);
  }

  void stop(const QString& why) {
    ++generation_;
    pending_calls_.clear();
    pending_results_ = QJsonArray();
    if (reply_ != nullptr) { reply_->abort(); }
    set_busy(false);
    log(why);
  }

  void on_send() {
    const auto text = input_->text().trimmed();
    if (text.isEmpty() || busy_) { return; }
    save_settings();
    if (base_url_->text().trimmed().isEmpty() || model_->text().trimmed().isEmpty()) {
      log(QStringLiteral("Fill in the provider URL and the model first."));
      return;
    }
    input_->clear();
    log(QStringLiteral("You: ") + text);
    if (history_.isEmpty()) {
      history_.append(Msg{{"role", "system"}, {"content", default_system_prompt()}});
    }
    history_.append(Msg{{"role", "user"}, {"content", text}});
    rounds_ = 0;
    set_busy(true);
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
      stop(QStringLiteral("Could not reach the editor's local command interface: ") + socket_->errorString());
      return;
    }
    send_rpc(1, QStringLiteral("initialize"),
             QJsonObject{{"protocolVersion", "2024-11-05"}, {"capabilities", QJsonObject{}},
                         {"clientInfo", QJsonObject{{"name", "patchy-android-agent"}, {"version", "1"}}}});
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
        QJsonObject fn{{"name", tool.value("name")}, {"description", tool.value("description")},
                       {"parameters", tool.value("inputSchema")}};
        tools_.append(QJsonObject{{"type", "function"}, {"function", fn}});
      }
      init_stage_ = 0;
      mcp_ready_ = true;
      if (after_ready_) { auto f = std::move(after_ready_); after_ready_ = nullptr; f(); }
      return;
    }
    const auto it = pending_calls_.find(id);
    if (it == pending_calls_.end()) { return; }
    const QString call_id = it.value();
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
        text += QStringLiteral("[image returned]\n");
      }
    }
    if (message.contains("error")) { text = QStringLiteral("Error: ") + message.value("error").toObject().value("message").toString(); }
    if (text.size() > kMaxToolText) { text = text.left(kMaxToolText) + QStringLiteral("\n...[truncated]"); }
    pending_results_.append(QJsonObject{{"id", call_id}, {"text", text}});
    if (!image_b64.isEmpty() && vision_->isChecked()) {
      last_image_ = QStringLiteral("data:%1;base64,%2").arg(image_mime, image_b64);
    }
    if (pending_calls_.isEmpty()) { finish_tool_round(); }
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

  // ---- Model call ----
  void call_model() {
    if (++rounds_ > kMaxRounds) { stop(QStringLiteral("Stopped after too many steps.")); return; }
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
    log(QStringLiteral("(thinking...)"));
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
        stop(QStringLiteral("Provider error: ") + error_text + QStringLiteral(" ") + QString::fromUtf8(data.left(600)));
        return;
      }
      on_model_reply(data);
    });
  }

  void on_model_reply(const QByteArray& data) {
    const auto doc = QJsonDocument::fromJson(data);
    const auto choices = doc.object().value("choices").toArray();
    if (choices.isEmpty()) { stop(QStringLiteral("Unexpected provider reply: ") + QString::fromUtf8(data.left(600))); return; }
    const auto message = choices.first().toObject().value("message").toObject();
    history_.append(message);
    const auto content = message.value("content").toString().trimmed();
    if (!content.isEmpty()) { log(QStringLiteral("Agent: ") + content); }
    const auto calls = message.value("tool_calls").toArray();
    if (calls.isEmpty()) { set_busy(false); return; }
    pending_results_ = QJsonArray();
    for (const auto& value : calls) {
      const auto call = value.toObject();
      const auto fn = call.value("function").toObject();
      const auto name = fn.value("name").toString();
      const auto args_doc = QJsonDocument::fromJson(fn.value("arguments").toString().toUtf8());
      const int id = next_id_++;
      pending_calls_.insert(id, call.value("id").toString());
      log(QStringLiteral("[tool] ") + name);
      send_rpc(id, QStringLiteral("tools/call"),
               QJsonObject{{"name", name}, {"arguments", args_doc.isObject() ? args_doc.object() : QJsonObject{}}});
    }
  }

  QLineEdit* base_url_{};
  QLineEdit* api_key_{};
  QLineEdit* model_{};
  QCheckBox* vision_{};
  QPlainTextEdit* transcript_{};
  QLineEdit* input_{};
  QPushButton* send_{};
  QPushButton* stop_{};
  QNetworkAccessManager* net_{};
  QLocalSocket* socket_{};
  QPointer<QNetworkReply> reply_;
  QByteArray rx_;
  QJsonArray history_;
  QJsonArray tools_;
  QJsonArray pending_results_;
  QMap<int, QString> pending_calls_;
  std::function<void()> after_ready_;
  QString last_image_;
  QString autotest_out_;
  int init_stage_{0};
  int next_id_{100};
  int rounds_{0};
  int generation_{0};
  bool mcp_ready_{false};
  bool busy_{false};
};

}  // namespace

void open_agent_dialog(QWidget* parent) {
  static QPointer<AgentDialog> dialog;
  if (dialog == nullptr) { dialog = new AgentDialog(parent); dialog->setAttribute(Qt::WA_DeleteOnClose); }
  dialog->showMaximized();
  dialog->raise();
  dialog->activateWindow();
}

}  // namespace patchy_android
