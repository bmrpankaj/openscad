#pragma once

#include <QDockWidget>
#include <QString>

class QComboBox;
class QLabel;
class QLineEdit;
class QNetworkAccessManager;
class QNetworkReply;
class QPushButton;
class QTextEdit;

class AiCommandDock : public QDockWidget
{
  Q_OBJECT

public:
  explicit AiCommandDock(QWidget *parent = nullptr);

  void sendCommand(const QString& command, const QString& sourceCode);
  void showError(const QString& message);

signals:
  void commandRequested(const QString& command);
  void codeGenerated(const QString& code);
  void codeRestoreRequested(const QString& code);

private slots:
  void onProviderChanged(int index);
  void onSendPressed();
  void onUndoPressed();
  void onReplyFinished(QNetworkReply *reply);

private:
  void setBusy(bool busy);
  void setStatus(const QString& message, bool error = false);
  void sendOllamaRequest(const QString& command, const QString& sourceCode);
  void sendGeminiRequest(const QString& command, const QString& sourceCode);
  QString buildPrompt(const QString& command, const QString& sourceCode) const;
  static QString extractCode(const QByteArray& body, const QString& provider, QString& error);
  static QString stripCodeFences(QString code);

  QComboBox *providerSelector = nullptr;
  QLineEdit *endpointEdit = nullptr;
  QLineEdit *modelEdit = nullptr;
  QLineEdit *apiKeyEdit = nullptr;
  QTextEdit *commandEdit = nullptr;
  QPushButton *sendButton = nullptr;
  QPushButton *undoButton = nullptr;
  QLabel *statusLabel = nullptr;
  QNetworkAccessManager *networkManager = nullptr;
  QString pendingOriginalCode;
  QString lastOriginalCode;
  bool busy = false;
};
