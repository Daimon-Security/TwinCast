#include "EngineClient.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTimer>
#include <QUrl>

EngineClient::EngineClient(QObject* parent) : QObject(parent) {
    connect(&ws_, &QWebSocket::connected, this, &EngineClient::onWsConnected);
    connect(&ws_, &QWebSocket::disconnected, this, &EngineClient::onWsDisconnected);
    connect(&ws_, &QWebSocket::textMessageReceived, this, &EngineClient::onWsTextMessage);
}

void EngineClient::connectToEngine(const QString& baseUrl) {
    base_url_ = baseUrl;
    QUrl wsUrl(baseUrl);
    wsUrl.setScheme(wsUrl.scheme() == "https" ? "wss" : "ws");
    wsUrl.setPath("/ws");
    ws_.open(wsUrl);
    refreshAll();
}

void EngineClient::onWsConnected() {
    connected_ = true;
    emit stateChanged();
    refreshAll();
}

void EngineClient::onWsDisconnected() {
    connected_ = false;
    emit stateChanged();
    QTimer::singleShot(1500, this, [this]() { connectToEngine(base_url_); });
}

void EngineClient::onWsTextMessage(const QString& msg) {
    const auto doc = QJsonDocument::fromJson(msg.toUtf8());
    if (!doc.isObject()) return;
    const auto root = doc.object();
    const QString ev = root.value("event").toString();
    const auto data = root.value("data").toObject();

    if (ev == "engine.telemetry") {
        on_air_ = data.value("on_air").toBool();
        station_name_ = data.value("station_name").toString();
        automation_mode_ = data.value("automation_mode").toString();
        const auto main = data.value("main").toObject();
        now_title_ = main.value("title").toString();
        now_artist_ = main.value("artist").toString();
        playback_state_ = main.value("state").toString();
        position_ms_ = static_cast<qint64>(main.value("position_ms").toDouble());
        duration_ms_ = static_cast<qint64>(main.value("duration_ms").toDouble());
        sac_enabled_ = main.value("stop_after_current").toBool();
        waveform_ = main.value("waveform").toArray().toVariantList();
        active_pads_ = data.value("active_pads").toArray().toVariantList();
        const auto meters = data.value("meters").toObject();
        peak_l_db_ = meters.value("peak_l_db").toDouble(-96.0);
        peak_r_db_ = meters.value("peak_r_db").toDouble(-96.0);
        rms_l_db_ = meters.value("rms_l_db").toDouble(-96.0);
        spectrum_ = meters.value("spectrum").toArray().toVariantList();
        mixer_channels_ = data.value("mixer").toArray().toVariantList();
        deck_a_ = data.value("deck_a").toObject().toVariantMap();
        deck_b_ = data.value("deck_b").toObject().toVariantMap();
        const auto rec = data.value("recording").toObject();
        recording_active_ = rec.value("active").toBool();
        recording_paused_ = rec.value("paused").toBool();
        recording_ms_ = static_cast<qint64>(rec.value("duration_ms").toDouble());
        cpu_percent_ = data.value("cpu").toInt();
        ram_percent_ = data.value("ram").toInt();
        disk_percent_ = data.value("disk").toInt();
        audio_backend_ = data.value("audio_backend").toString();
        sample_rate_ = data.value("sample_rate").toInt(44100);
        underruns_ = data.value("underruns").toInt();
        emit stateChanged();
    } else if (ev == "playlist.updated" || ev == "playback.started") {
        fetchJsonArray("/api/v1/playlist", playlist_, &EngineClient::playlistChanged);
    } else if (ev == "cart.updated") {
        fetchJsonArray("/api/v1/cart", cart_pads_, &EngineClient::cartChanged);
    } else if (ev == "source.on_air" || ev == "source.cued") {
        fetchJsonArray("/api/v1/sources", sources_, &EngineClient::sourcesChanged);
    }
}

void EngineClient::sendPost(const QString& path, const QByteArray& jsonBody) {
    QNetworkRequest req(QUrl(base_url_ + path));
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    auto* reply = nam_.post(req, jsonBody);
    connect(reply, &QNetworkReply::finished, this, [this, reply, path]() {
        const QByteArray raw = reply->readAll();
        const auto doc = QJsonDocument::fromJson(raw);
        if (reply->error() != QNetworkReply::NoError) {
            if (doc.isObject() && doc.object().contains("error")) {
                last_error_ = doc.object().value("error").toString(reply->errorString());
            } else {
                last_error_ = reply->errorString();
            }
            emit errorOccurred();
            reply->deleteLater();
            return;
        }
        if (doc.isObject()) {
            const auto obj = doc.object();
            if (obj.contains("token")) {
                last_generated_token_ = obj.value("token").toString();
                emit tokenGenerated();
            }
            if (obj.contains("ok") && !obj.value("ok").toBool()) {
                last_error_ = obj.value("error").toString("Operación rechazada");
                emit errorOccurred();
            } else if (!last_error_.isEmpty()) {
                last_error_.clear();
                emit errorOccurred();
            }
        }
        if (path.startsWith("/api/v1/playlist") || path.startsWith("/api/v1/sources") ||
            path.startsWith("/api/v1/auth") || path.startsWith("/api/v1/plugins") ||
            path.startsWith("/api/v1/stations") || path.startsWith("/api/v1/schedule") ||
            path.startsWith("/api/v1/clocks") || path.startsWith("/api/v1/media") ||
            path.startsWith("/api/v1/recording") || path.startsWith("/api/v1/rotation") ||
            path.startsWith("/api/v1/cart") || path.startsWith("/api/v1/commercials") ||
            path.startsWith("/api/v1/decks") || path.startsWith("/api/v1/station/setup")) {
            refreshAll();
        }
        reply->deleteLater();
    });
}

void EngineClient::createAndConnectSource(const QString& name, const QString& type, const QString& channelKey, const QString& endpoint, const QString& protocol, int port) {
    QJsonObject createObj;
    const QString sid = "src_" + QString::number(QDateTime::currentMSecsSinceEpoch());
    createObj["id"] = sid;
    createObj["name"] = name;
    createObj["type"] = type;
    createObj["channel_key"] = channelKey;
    createObj["endpoint"] = (endpoint.contains("://") || protocol == "audio_input")
        ? endpoint
        : (protocol + "://0.0.0.0:" + endpoint);

    QNetworkRequest reqCreate(QUrl(base_url_ + "/api/v1/sources/create"));
    reqCreate.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    auto* r1 = nam_.post(reqCreate, QJsonDocument(createObj).toJson(QJsonDocument::Compact));
    connect(r1, &QNetworkReply::finished, this, [this, r1, sid, endpoint, protocol, port]() {
        const auto err = r1->error();
        r1->deleteLater();
        if (err != QNetworkReply::NoError) {
            last_error_ = "Error creando fuente";
            emit errorOccurred();
            return;
        }
        QJsonObject connObj;
        connObj["source_id"] = sid;
        connObj["protocol"] = protocol;
        connObj["endpoint"] = endpoint;
        connObj["port"] = port;
        sendPost("/api/v1/sources/connect", QJsonDocument(connObj).toJson(QJsonDocument::Compact));
    });
}

void EngineClient::pflMedia(const QString& mediaId) {
    QNetworkRequest reqLoad(QUrl(base_url_ + "/api/v1/decks/deck_a/load"));
    reqLoad.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    auto* r1 = nam_.post(reqLoad, ("{\"media_id\":\"" + mediaId + "\"}").toUtf8());
    connect(r1, &QNetworkReply::finished, this, [this, r1]() {
        const auto err = r1->error();
        r1->deleteLater();
        if (err != QNetworkReply::NoError) {
            last_error_ = "Error cargando audio en PFL";
            emit errorOccurred();
            return;
        }
        QNetworkRequest reqCue(QUrl(base_url_ + "/api/v1/decks/deck_a/cue"));
        reqCue.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
        auto* r2 = nam_.post(reqCue, QByteArray("{\"pfl\":true}"));
        connect(r2, &QNetworkReply::finished, this, [this, r2]() {
            r2->deleteLater();
            sendPost("/api/v1/decks/deck_a/play", "{}");
        });
    });
}

void EngineClient::refreshAll() {
    fetchJsonObject("/api/v1/station/setup", station_setup_, &EngineClient::secondaryChanged);
    fetchJsonArray("/api/v1/playlist", playlist_, &EngineClient::playlistChanged);
    fetchJsonArray("/api/v1/cart", cart_pads_, &EngineClient::cartChanged);
    fetchJsonArray("/api/v1/sources", sources_, &EngineClient::sourcesChanged);
    fetchJsonArray("/api/v1/clocks", clocks_, &EngineClient::secondaryChanged);
    fetchJsonArray("/api/v1/schedule", schedule_, &EngineClient::secondaryChanged);
    fetchJsonObject("/api/v1/rotation", rotation_, &EngineClient::secondaryChanged);
    fetchJsonArray("/api/v1/commercials", commercials_, &EngineClient::secondaryChanged);
    fetchJsonArray("/api/v1/media", media_items_, &EngineClient::secondaryChanged);
    fetchJsonArray("/api/v1/logs", logs_, &EngineClient::secondaryChanged);
    fetchJsonArray("/api/v1/stations", stations_, &EngineClient::secondaryChanged);
    fetchJsonArray("/api/v1/plugins", plugins_, &EngineClient::secondaryChanged);
    fetchJsonArray("/api/v1/auth/tokens", api_tokens_, &EngineClient::secondaryChanged);
    fetchJsonArray("/api/v1/recordings", recordings_, &EngineClient::secondaryChanged);
}

void EngineClient::fetchJsonObject(const QString& path, QVariantMap& target, void (EngineClient::*signal)()) {
    QNetworkRequest req(QUrl(base_url_ + path));
    auto* reply = nam_.get(req);
    connect(reply, &QNetworkReply::finished, this, [this, reply, &target, signal]() {
        if (reply->error() == QNetworkReply::NoError) {
            const auto doc = QJsonDocument::fromJson(reply->readAll());
            if (doc.isObject()) {
                target = doc.object().toVariantMap();
                emit (this->*signal)();
            }
        } else {
            last_error_ = reply->errorString();
            emit errorOccurred();
        }
        reply->deleteLater();
    });
}

void EngineClient::fetchJsonArray(const QString& path, QVariantList& target, void (EngineClient::*signal)()) {
    QNetworkRequest req(QUrl(base_url_ + path));
    auto* reply = nam_.get(req);
    connect(reply, &QNetworkReply::finished, this, [this, reply, &target, signal]() {
        if (reply->error() == QNetworkReply::NoError) {
            const auto doc = QJsonDocument::fromJson(reply->readAll());
            if (doc.isArray()) {
                target = doc.array().toVariantList();
                emit (this->*signal)();
            }
        }
        reply->deleteLater();
    });
}
