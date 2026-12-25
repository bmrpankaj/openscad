#include "gui/AiCommandDock.h"

#include <QComboBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPushButton>
#include <QRegularExpression>
#include <QTextEdit>
#include <QUrl>
#include <QVBoxLayout>

namespace {

constexpr const char *ollamaEndpoint = "http://localhost:11434/api/generate";
constexpr const char *ollamaModel = "llama3.2";
constexpr const char *geminiEndpoint =
  "https://generativelanguage.googleapis.com/v1beta/models/gemini-2.0-flash:generateContent";

}  // namespace

AiCommandDock::AiCommandDock(QWidget *parent) : QDockWidget(tr("AI Command Box"), parent)
{
  setObjectName("aiCommandDock");
  setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea | Qt::BottomDockWidgetArea);

  auto *content = new QWidget(this);
  auto *layout = new QVBoxLayout(content);
  auto *providerLayout = new QFormLayout();

  providerSelector = new QComboBox(content);
  providerSelector->addItem(tr("Local Ollama"), QStringLiteral("ollama"));
  providerSelector->addItem(tr("Google Gemini"), QStringLiteral("gemini"));
  providerLayout->addRow(tr("Provider"), providerSelector);

  endpointEdit = new QLineEdit(QString::fromLatin1(ollamaEndpoint), content);
  endpointEdit->setPlaceholderText(tr("API endpoint"));
  providerLayout->addRow(tr("Endpoint"), endpointEdit);

  modelEdit = new QLineEdit(QString::fromLatin1(ollamaModel), content);
  modelEdit->setPlaceholderText(tr("Model name"));
  providerLayout->addRow(tr("Model"), modelEdit);

  apiKeyEdit = new QLineEdit(content);
  apiKeyEdit->setEchoMode(QLineEdit::Password);
  apiKeyEdit->setPlaceholderText(tr("Required for Gemini"));
  providerLayout->addRow(tr("API key"), apiKeyEdit);
  layout->addLayout(providerLayout);

  commandEdit = new QTextEdit(content);
  commandEdit->setAcceptRichText(false);
  commandEdit->setPlaceholderText(
    tr("Describe the OpenSCAD change, for example: change laser bore to 8mm"));
  commandEdit->setMinimumHeight(90);
  layout->addWidget(commandEdit);

  auto *buttonLayout = new QHBoxLayout();
  sendButton = new QPushButton(tr("Send"), content);
  undoButton = new QPushButton(tr("Undo Last AI Edit"), content);
  undoButton->setEnabled(false);
  buttonLayout->addWidget(sendButton);
  buttonLayout->addWidget(undoButton);
  layout->addLayout(buttonLayout);

  statusLabel = new QLabel(tr("Ready"), content);
  statusLabel->setWordWrap(true);
  layout->addWidget(statusLabel);

  networkManager = new QNetworkAccessManager(this);
  connect(networkManager, &QNetworkAccessManager::finished, this, &AiCommandDock::onReplyFinished);
  connect(providerSelector, qOverload<int>(&QComboBox::currentIndexChanged), this,
          &AiCommandDock::onProviderChanged);
  connect(sendButton, &QPushButton::clicked, this, &AiCommandDock::onSendPressed);
  connect(undoButton, &QPushButton::clicked, this, &AiCommandDock::onUndoPressed);
  connect(commandEdit, &QTextEdit::textChanged, this, [this]() {
    if (!busy) sendButton->setEnabled(!commandEdit->toPlainText().trimmed().isEmpty());
  });

  sendButton->setDefault(true);
  sendButton->setEnabled(false);
  apiKeyEdit->setEnabled(false);
  setWidget(content);
}

void AiCommandDock::sendCommand(const QString& command, const QString& sourceCode)
{
  if (busy) return;

  if (endpointEdit->text().trimmed().isEmpty()) {
    setStatus(tr("Endpoint is required."), true);
    return;
  }
  const QString provider = providerSelector->currentData().toString();
  if (provider == QStringLiteral("ollama") && modelEdit->text().trimmed().isEmpty()) {
    setStatus(tr("Model name is required."), true);
    return;
  }
  if (provider == QStringLiteral("gemini") && apiKeyEdit->text().trimmed().isEmpty()) {
    setStatus(tr("A Gemini API key is required."), true);
    return;
  }

  pendingOriginalCode = sourceCode;
  if (provider == QStringLiteral("gemini")) {
    sendGeminiRequest(command, sourceCode);
  } else {
    sendOllamaRequest(command, sourceCode);
  }
}

void AiCommandDock::onProviderChanged(int index)
{
  const QString provider = providerSelector->itemData(index).toString();
  if (provider == QStringLiteral("gemini")) {
    endpointEdit->setText(QString::fromLatin1(geminiEndpoint));
    modelEdit->setEnabled(false);
    apiKeyEdit->setEnabled(true);
  } else {
    endpointEdit->setText(QString::fromLatin1(ollamaEndpoint));
    modelEdit->setEnabled(true);
    apiKeyEdit->setEnabled(false);
  }
}

void AiCommandDock::onSendPressed()
{
  const QString command = commandEdit->toPlainText().trimmed();
  if (command.isEmpty() || busy) return;

  setStatus(tr("Reading editor..."));
  emit commandRequested(command);
}

void AiCommandDock::onUndoPressed()
{
  if (lastOriginalCode.isNull()) return;

  const QString code = lastOriginalCode;
  lastOriginalCode.clear();
  undoButton->setEnabled(false);
  setStatus(tr("Restored previous code."));
  emit codeRestoreRequested(code);
}

void AiCommandDock::onReplyFinished(QNetworkReply *reply)
{
  const QByteArray body = reply->readAll();
  const QNetworkReply::NetworkError networkError = reply->error();
  const QString provider = reply->property("provider").toString();
  const QString networkMessage = reply->errorString();
  reply->deleteLater();

  if (networkError != QNetworkReply::NoError) {
    QString message = networkMessage;
    if (!body.isEmpty()) {
      QJsonParseError parseError;
      const QJsonDocument document = QJsonDocument::fromJson(body, &parseError);
      if (parseError.error == QJsonParseError::NoError && document.object().contains("error")) {
        const QJsonValue errorValue = document.object().value("error");
        message = errorValue.isObject() ? errorValue.toObject().value("message").toString(message)
                                        : errorValue.toString(message);
      }
    }
    setStatus(tr("Request failed: %1").arg(message), true);
    setBusy(false);
    return;
  }

  QString error;
  QString code = extractCode(body, provider, error);
  if (!error.isEmpty()) {
    setStatus(error, true);
    setBusy(false);
    return;
  }

  code = stripCodeFences(code);
  if (code.trimmed().isEmpty()) {
    setStatus(tr("The AI response did not contain OpenSCAD code."), true);
    setBusy(false);
    return;
  }

  lastOriginalCode = pendingOriginalCode;
  pendingOriginalCode.clear();
  undoButton->setEnabled(!lastOriginalCode.isNull());
  setStatus(tr("Updated"));
  setBusy(false);
  emit codeGenerated(code);
}

void AiCommandDock::setBusy(bool value)
{
  busy = value;
  sendButton->setEnabled(!busy && !commandEdit->toPlainText().trimmed().isEmpty());
  endpointEdit->setEnabled(!busy);
  modelEdit->setEnabled(!busy && providerSelector->currentData().toString() == QStringLiteral("ollama"));
  providerSelector->setEnabled(!busy);
  apiKeyEdit->setEnabled(!busy &&
                         providerSelector->currentData().toString() == QStringLiteral("gemini"));
  commandEdit->setEnabled(!busy);
}

void AiCommandDock::setStatus(const QString& message, bool error)
{
  statusLabel->setText(message);
  statusLabel->setStyleSheet(error ? QStringLiteral("color: #dc2626;") : QString());
}

void AiCommandDock::showError(const QString& message)
{
  setStatus(message, true);
}

void AiCommandDock::sendOllamaRequest(const QString& command, const QString& sourceCode)
{
  QNetworkRequest request(QUrl(endpointEdit->text().trimmed()));
  request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));

  QJsonObject body;
  body.insert(QStringLiteral("model"), modelEdit->text().trimmed());
  body.insert(QStringLiteral("prompt"), buildPrompt(command, sourceCode));
  body.insert(QStringLiteral("stream"), false);

  QNetworkReply *reply =
    networkManager->post(request, QJsonDocument(body).toJson(QJsonDocument::Compact));
  reply->setProperty("provider", QStringLiteral("ollama"));
  setStatus(tr("Sending..."));
  setBusy(true);
}

void AiCommandDock::sendGeminiRequest(const QString& command, const QString& sourceCode)
{
  QNetworkRequest request(QUrl(endpointEdit->text().trimmed()));
  request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
  request.setRawHeader("x-goog-api-key", apiKeyEdit->text().trimmed().toUtf8());

  QJsonObject part;
  part.insert(QStringLiteral("text"), buildPrompt(command, sourceCode));
  QJsonArray parts;
  parts.append(part);
  QJsonObject content;
  content.insert(QStringLiteral("parts"), parts);
  QJsonArray contents;
  contents.append(content);
  QJsonObject body;
  body.insert(QStringLiteral("contents"), contents);
  body.insert(QStringLiteral("generationConfig"), QJsonObject{{QStringLiteral("temperature"), 0.0}});

  QNetworkReply *reply =
    networkManager->post(request, QJsonDocument(body).toJson(QJsonDocument::Compact));
  reply->setProperty("provider", QStringLiteral("gemini"));
  setStatus(tr("Sending..."));
  setBusy(true);
}

QString AiCommandDock::buildPrompt(const QString& command, const QString& sourceCode) const
{
  return tr(
           "Modify the following OpenSCAD source according to the user's request. "
           "Return only the complete updated OpenSCAD source code, with no markdown or explanation.\n\n"
           "USER REQUEST:\n%1\n\nCURRENT OPENSCAD SOURCE:\n%2")
    .arg(command, sourceCode);
}

QString AiCommandDock::extractCode(const QByteArray& body, const QString& provider, QString& error)
{
  QJsonParseError parseError;
  const QJsonDocument document = QJsonDocument::fromJson(body, &parseError);
  if (parseError.error != QJsonParseError::NoError) {
    error = tr("Invalid JSON response: %1").arg(parseError.errorString());
    return {};
  }

  const QJsonObject root = document.object();
  if (provider == QStringLiteral("ollama")) {
    if (!root.value(QStringLiteral("response")).isString()) {
      error = tr("The Ollama response did not contain a response string.");
      return {};
    }
    return root.value(QStringLiteral("response")).toString();
  }

  const QJsonArray candidates = root.value(QStringLiteral("candidates")).toArray();
  if (candidates.isEmpty()) {
    error = tr("The Gemini response did not contain any candidates.");
    return {};
  }
  const QJsonArray parts = candidates.first()
                             .toObject()
                             .value(QStringLiteral("content"))
                             .toObject()
                             .value(QStringLiteral("parts"))
                             .toArray();
  QString result;
  for (const QJsonValue& partValue : parts) {
    result += partValue.toObject().value(QStringLiteral("text")).toString();
  }
  if (result.trimmed().isEmpty()) {
    error = tr("The Gemini response did not contain generated text.");
  }
  return result;
}

QString AiCommandDock::stripCodeFences(QString code)
{
  code = code.trimmed();
  static const QRegularExpression openingFence(QStringLiteral("^```[^\\r\\n]*\\r?\\n?"));
  static const QRegularExpression closingFence(QStringLiteral("\\r?\\n```\\s*$"));
  code.remove(openingFence);
  code.remove(closingFence);
  return code.trimmed();
}
