#include <QGuiApplication>
#include <QIcon>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include "EngineClient.h"

int main(int argc, char* argv[]) {
    QGuiApplication app(argc, argv);
    app.setOrganizationName("TwinCast");
    app.setApplicationName("TwinCast Radio Suite Pro");
    app.setApplicationVersion("4.2.0");
    app.setWindowIcon(QIcon(":/icons/twincast-256.png"));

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
