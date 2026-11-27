#pragma once
#include <QObject>
#include <QTcpServer>
#include <QTcpSocket>
#include <QJsonObject>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <atomic>
#include <string>

namespace a360 {

struct ApiJob {
    std::string id;
    std::string type;   // "render" or "compose"
    std::string status; // "running", "done", "error", "cancelled"
    std::string outputPath;
    std::string message;
    int framesDone = 0;
    int totalFrames = 0;
    double fps = 0.0;
    double etaSec = 0.0;
    std::atomic<bool> cancel{false};
    std::thread worker;

    ~ApiJob() {
        cancel.store(true);
        if (worker.joinable()) worker.join();
    }
};

class LocalApiServer : public QObject {
    Q_OBJECT
public:
    explicit LocalApiServer(QObject* parent = nullptr);
    ~LocalApiServer() override;

    bool start(quint16 port = 8765, const QString& host = "127.0.0.1");
    void stop();
    bool isRunning() const { return server_ && server_->isListening(); }
    quint16 port() const { return server_ ? server_->serverPort() : 0; }

private slots:
    void onNewConnection();

private:
    void handleHttpRequest(QTcpSocket* sock, const QByteArray& raw);
    void sendJson(QTcpSocket* sock, int statusCode, const QJsonObject& obj);

    QJsonObject handleHealth();
    QJsonObject handleSchema();
    QJsonObject handleProbe(const QJsonObject& body, int& code);
    QJsonObject handleSnapshot(const QJsonObject& body, int& code);
    QJsonObject handleContactSheet(const QJsonObject& body, int& code);
    QJsonObject handleProjectSave(const QJsonObject& body, int& code);
    QJsonObject handleProjectLoad(const QJsonObject& body, int& code);
    QJsonObject handleRender(const QJsonObject& body, int& code);
    QJsonObject handleCompose(const QJsonObject& body, int& code);
    QJsonObject handleJobsList();
    QJsonObject handleJobGet(const std::string& id, int& code);
    QJsonObject handleJobDelete(const std::string& id, int& code);

    QTcpServer* server_ = nullptr;
    std::mutex jobsMtx_;
    std::map<std::string, std::shared_ptr<ApiJob>> jobs_;
    std::atomic<int> nextJobId_{1};
};

} // namespace a360
