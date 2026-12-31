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
    app.setWindowIcon(QIcon(":/icons/twincast.svg"));

    EngineClient engineClient;
    engineClient.connectToEngine("http://127.0.0.1:8080");

    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("engineClient", &engineClient);
    engine.loadFromModule("TwinCast.Console", "Main");
    if (engine.rootObjects().isEmpty()) {
        return -1;
    }
    return app.exec();
}
