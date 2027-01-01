#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QIcon>
#include <QProcess>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QTcpSocket>
#include <QThread>
#include "EngineClient.h"

namespace {
bool isEngineListening(const QString& host, quint16 port) {
    QTcpSocket sock;
    sock.connectToHost(host, port);
    return sock.waitForConnected(250);
}

void ensureEngineRunning() {
    if (isEngineListening("127.0.0.1", 8080)) {
        return;
    }

    const QString appDir = QCoreApplication::applicationDirPath();
#ifdef _WIN32
    const QString binName = "twincast-engine.exe";
#else
    const QString binName = "twincast-engine";
#endif
    QString enginePath = QDir(appDir).filePath(binName);
    if (!QFileInfo::exists(enginePath)) {
        return;
    }

    QString workDir = appDir;
#ifdef __APPLE__
    const QString resDir = QDir(appDir).absoluteFilePath("../Resources");
    if (QFileInfo::exists(QDir(resDir).filePath("ui"))) {
        workDir = resDir;
    }
#endif

    QProcess::startDetached(enginePath, QStringList() << "--port" << "8080", workDir);

    for (int i = 0; i < 20; ++i) {
        if (isEngineListening("127.0.0.1", 8080)) {
            break;
        }
        QThread::msleep(100);
    }
}
} // namespace

int main(int argc, char* argv[]) {
    QGuiApplication app(argc, argv);
    app.setOrganizationName("TwinCast");
    app.setApplicationName("TwinCast Radio Suite Pro");
    app.setApplicationVersion("4.3.1");
    app.setWindowIcon(QIcon(":/icons/twincast-256.png"));

    ensureEngineRunning();

    EngineClient engineClient;
    engineClient.connectToEngine("http://127.0.0.1:8080");

    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("engineClient", &engineClient);
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    engine.loadFromModule("TwinCast.Console", "Main");
#else
    engine.load(QUrl(QStringLiteral("qrc:/TwinCast/Console/qml/Main.qml")));
#endif
    if (engine.rootObjects().isEmpty()) {
        return -1;
    }
    return app.exec();
}
