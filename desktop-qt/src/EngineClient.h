#pragma once

#include <QObject>
#include <QNetworkAccessManager>
#include <QWebSocket>
#include <QVariantList>
#include <QString>

class EngineClient : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool connected READ connected NOTIFY stateChanged)
    Q_PROPERTY(bool onAir READ onAir NOTIFY stateChanged)
    Q_PROPERTY(QString stationName READ stationName NOTIFY stateChanged)
    Q_PROPERTY(QString automationMode READ automationMode NOTIFY stateChanged)
    Q_PROPERTY(QString nowTitle READ nowTitle NOTIFY stateChanged)
    Q_PROPERTY(QString nowArtist READ nowArtist NOTIFY stateChanged)
    Q_PROPERTY(QString playbackState READ playbackState NOTIFY stateChanged)
    Q_PROPERTY(qint64 positionMs READ positionMs NOTIFY stateChanged)
    Q_PROPERTY(qint64 durationMs READ durationMs NOTIFY stateChanged)
    Q_PROPERTY(double peakLDb READ peakLDb NOTIFY stateChanged)
    Q_PROPERTY(double peakRDb READ peakRDb NOTIFY stateChanged)
    Q_PROPERTY(double rmsLDb READ rmsLDb NOTIFY stateChanged)
    Q_PROPERTY(bool sacEnabled READ sacEnabled NOTIFY stateChanged)
    Q_PROPERTY(bool recordingActive READ recordingActive NOTIFY stateChanged)
    Q_PROPERTY(bool recordingPaused READ recordingPaused NOTIFY stateChanged)
    Q_PROPERTY(qint64 recordingMs READ recordingMs NOTIFY stateChanged)
    Q_PROPERTY(int cpuPercent READ cpuPercent NOTIFY stateChanged)
    Q_PROPERTY(int ramPercent READ ramPercent NOTIFY stateChanged)
    Q_PROPERTY(int diskPercent READ diskPercent NOTIFY stateChanged)
    Q_PROPERTY(QString audioBackend READ audioBackend NOTIFY stateChanged)
    Q_PROPERTY(int sampleRate READ sampleRate NOTIFY stateChanged)
    Q_PROPERTY(int underruns READ underruns NOTIFY stateChanged)
    Q_PROPERTY(QVariantList waveform READ waveform NOTIFY stateChanged)
    Q_PROPERTY(QVariantList activePads READ activePads NOTIFY stateChanged)
    Q_PROPERTY(QVariantList spectrum READ spectrum NOTIFY stateChanged)
    Q_PROPERTY(QVariantList mixerChannels READ mixerChannels NOTIFY stateChanged)
    Q_PROPERTY(QVariantMap deckA READ deckA NOTIFY stateChanged)
    Q_PROPERTY(QVariantMap deckB READ deckB NOTIFY stateChanged)
    Q_PROPERTY(QVariantList playlist READ playlist NOTIFY playlistChanged)
    Q_PROPERTY(QVariantList cartPads READ cartPads NOTIFY cartChanged)
    Q_PROPERTY(QVariantList sources READ sources NOTIFY sourcesChanged)
    Q_PROPERTY(QVariantList clocks READ clocks NOTIFY secondaryChanged)
    Q_PROPERTY(QVariantList schedule READ schedule NOTIFY secondaryChanged)
    Q_PROPERTY(QVariantMap rotation READ rotation NOTIFY secondaryChanged)
    Q_PROPERTY(QVariantList commercials READ commercials NOTIFY secondaryChanged)
    Q_PROPERTY(QVariantList mediaItems READ mediaItems NOTIFY secondaryChanged)
    Q_PROPERTY(QVariantList logs READ logs NOTIFY secondaryChanged)
    Q_PROPERTY(QVariantList stations READ stations NOTIFY secondaryChanged)
    Q_PROPERTY(QVariantList plugins READ plugins NOTIFY secondaryChanged)
    Q_PROPERTY(QVariantList apiTokens READ apiTokens NOTIFY secondaryChanged)
    Q_PROPERTY(QVariantList recordings READ recordings NOTIFY secondaryChanged)
    Q_PROPERTY(QVariantMap stationSetup READ stationSetup NOTIFY secondaryChanged)
    Q_PROPERTY(bool setupCompleted READ setupCompleted NOTIFY secondaryChanged)
    Q_PROPERTY(QString lastGeneratedToken READ lastGeneratedToken NOTIFY tokenGenerated)
    Q_PROPERTY(QString lastError READ lastError NOTIFY errorOccurred)

public:
    explicit EngineClient(QObject* parent = nullptr);

    Q_INVOKABLE void connectToEngine(const QString& baseUrl = "http://127.0.0.1:8080");
    Q_INVOKABLE void sendPost(const QString& path, const QByteArray& jsonBody = "{}");
    Q_INVOKABLE void createAndConnectSource(const QString& name, const QString& type, const QString& channelKey, const QString& endpoint, const QString& protocol, int port);
    Q_INVOKABLE void pflMedia(const QString& mediaId);
    Q_INVOKABLE void refreshAll();

    bool connected() const { return connected_; }
    bool onAir() const { return on_air_; }
    QString stationName() const { return station_name_; }
    QString automationMode() const { return automation_mode_; }
    QString nowTitle() const { return now_title_; }
    QString nowArtist() const { return now_artist_; }
    QString playbackState() const { return playback_state_; }
    qint64 positionMs() const { return position_ms_; }
    qint64 durationMs() const { return duration_ms_; }
    double peakLDb() const { return peak_l_db_; }
    double peakRDb() const { return peak_r_db_; }
    double rmsLDb() const { return rms_l_db_; }
    bool sacEnabled() const { return sac_enabled_; }
    bool recordingActive() const { return recording_active_; }
    bool recordingPaused() const { return recording_paused_; }
    qint64 recordingMs() const { return recording_ms_; }
    int cpuPercent() const { return cpu_percent_; }
    int ramPercent() const { return ram_percent_; }
    int diskPercent() const { return disk_percent_; }
    QString audioBackend() const { return audio_backend_; }
    int sampleRate() const { return sample_rate_; }
    int underruns() const { return underruns_; }
    QVariantList waveform() const { return waveform_; }
    QVariantList activePads() const { return active_pads_; }
    QVariantList spectrum() const { return spectrum_; }
    QVariantList mixerChannels() const { return mixer_channels_; }
    QVariantMap deckA() const { return deck_a_; }
    QVariantMap deckB() const { return deck_b_; }
    QVariantList playlist() const { return playlist_; }
    QVariantList cartPads() const { return cart_pads_; }
    QVariantList sources() const { return sources_; }
    QVariantList clocks() const { return clocks_; }
    QVariantList schedule() const { return schedule_; }
    QVariantMap rotation() const { return rotation_; }
    QVariantList commercials() const { return commercials_; }
    QVariantList mediaItems() const { return media_items_; }
    QVariantList logs() const { return logs_; }
    QVariantList stations() const { return stations_; }
    QVariantList plugins() const { return plugins_; }
    QVariantList apiTokens() const { return api_tokens_; }
    QVariantList recordings() const { return recordings_; }
    QVariantMap stationSetup() const { return station_setup_; }
    bool setupCompleted() const { return station_setup_.value("setup_completed", true).toBool(); }
    QString lastGeneratedToken() const { return last_generated_token_; }
    QString lastError() const { return last_error_; }

signals:
    void stateChanged();
    void playlistChanged();
    void cartChanged();
    void sourcesChanged();
    void secondaryChanged();
    void tokenGenerated();
    void errorOccurred();

private slots:
    void onWsConnected();
    void onWsDisconnected();
    void onWsTextMessage(const QString& msg);

private:
    void fetchJsonArray(const QString& path, QVariantList& target, void (EngineClient::*signal)());
    void fetchJsonObject(const QString& path, QVariantMap& target, void (EngineClient::*signal)());

    QString base_url_ = "http://127.0.0.1:8080";
    QNetworkAccessManager nam_;
    QWebSocket ws_;

    bool connected_ = false;
    bool on_air_ = false;
    QString station_name_ = "Twin FM 96.9";
    QString automation_mode_ = "AUTO";
    QString now_title_ = "Sin pista";
    QString now_artist_ = "--";
    QString playback_state_ = "stopped";
    qint64 position_ms_ = 0;
    qint64 duration_ms_ = 0;
    double peak_l_db_ = -96.0;
    double peak_r_db_ = -96.0;
    double rms_l_db_ = -96.0;
    bool sac_enabled_ = false;
    bool recording_active_ = false;
    bool recording_paused_ = false;
    qint64 recording_ms_ = 0;
    int cpu_percent_ = 0;
    int ram_percent_ = 0;
    int disk_percent_ = 0;
    QString audio_backend_ = "--";
    int sample_rate_ = 44100;
    int underruns_ = 0;
    QVariantList waveform_;
    QVariantList active_pads_;
    QVariantList spectrum_;
    QVariantList mixer_channels_;
    QVariantMap deck_a_;
    QVariantMap deck_b_;

    QVariantList playlist_;
    QVariantList cart_pads_;
    QVariantList sources_;
    QVariantList clocks_;
    QVariantList schedule_;
    QVariantMap rotation_;
    QVariantList commercials_;
    QVariantList media_items_;
    QVariantList logs_;
    QVariantList stations_;
    QVariantList plugins_;
    QVariantList api_tokens_;
    QVariantList recordings_;
    QVariantMap station_setup_;
    QString last_generated_token_;
    QString last_error_;
};
