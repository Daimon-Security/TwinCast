#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QIcon>
#include <QProcess>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QStandardPaths>
#include <QTcpSocket>
#include <QThread>
#include "EngineClient.h"

namespace {
bool isEngineListening(const QString& host, quint16 port) {
    QTcpSocket sock;
    sock.connectToHost(host, port);
    return sock.waitForConnected(250);
}

QString resolveUiDir(const QString& appDir) {
    const QStringList candidates = {
        QDir(appDir).filePath("ui"),
        QDir(appDir).absoluteFilePath("../Resources/ui"),
        QDir(appDir).absoluteFilePath("../share/twincast/ui"),
        QStringLiteral("/usr/share/twincast/ui")
    };
    for (const QString& c : candidates) {
        if (QFileInfo::exists(c)) return QDir(c).canonicalPath();
    }
    return QDir(appDir).filePath("ui");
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

    QString dataDir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (dataDir.isEmpty()) {
        dataDir = QDir::homePath() + "/.local/share/TwinCast";
    }
    QDir().mkpath(dataDir);

    const QString uiDir = resolveUiDir(appDir);
    const QStringList args = {"--port", "8080", "--data-dir", dataDir, "--ui-dir", uiDir};
    if (!QProcess::startDetached(enginePath, args, dataDir)) {
        return;
    }

    for (int i = 0; i < 25; ++i) {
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
    app.setApplicationVersion("4.3.2");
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
