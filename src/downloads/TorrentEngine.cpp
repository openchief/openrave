#include "TorrentEngine.h"

#include "AppHome.h"
#include "DownloadsData.h"

#include <QDeadlineTimer>
#include <QDir>
#include <QFile>
#include <QSaveFile>

#include <libtorrent/alert_types.hpp>
#include <libtorrent/load_torrent.hpp>
#include <libtorrent/magnet_uri.hpp>
#include <libtorrent/read_resume_data.hpp>
#include <libtorrent/session.hpp>
#include <libtorrent/session_params.hpp>
#include <libtorrent/torrent_status.hpp>
#include <libtorrent/write_resume_data.hpp>

namespace lt = libtorrent;

namespace {
QString hex(const lt::sha1_hash &hash)
{
    return QString::fromLatin1(QByteArray(reinterpret_cast<const char *>(hash.data()), int(hash.size())).toHex());
}

QByteArray readSmall(const QString &path, qint64 max)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > max)
        return {};
    return file.readAll();
}

bool writeFile(const QString &path, const std::vector<char> &data)
{
    QSaveFile file(path); // never half a file after a crash
    return file.open(QIODevice::WriteOnly) && file.write(data.data(), qint64(data.size())) == qint64(data.size()) && file.commit();
}
} // namespace

QString TorrentEngine::stateDir() { return AppHome::path() + QStringLiteral("/downloads"); }

TorrentEngine::TorrentEngine(const QString &folder, QObject *parent)
    : DownloadBackend(parent), m_folder(folder)
{
    QDir().mkpath(stateDir());
    lt::session_params params;
    const QByteArray state = readSmall(stateDir() + QStringLiteral("/session.dat"), 4 * 1024 * 1024);
    if (!state.isEmpty()) {
        try {
            params = lt::read_session_params({state.constData(), state.size()});
        } catch (const std::exception &) { // a damaged file: start afresh (the DHT relearns its nodes)
        }
    }
    params.settings.set_int(lt::settings_pack::alert_mask,
                            lt::alert_category::error | lt::alert_category::status | lt::alert_category::storage);
    params.settings.set_str(lt::settings_pack::user_agent, "OpenRave");
    params.settings.set_int(lt::settings_pack::stop_tracker_timeout, 1); // quitting never waits long on a tracker
#ifdef OPENRAVE_HOOKS
    // Tests: peers only from a magnet's x.pe or ones that connect to us, on this computer; nothing asks the DHT, trackers
    // or the router. Its value is the port to listen on (tests/downloads_local.py), or anything under 1024 for any.
    if (qEnvironmentVariableIsSet("OPENRAVE_TORRENT_OFFLINE")) {
        const int port = qEnvironmentVariableIntValue("OPENRAVE_TORRENT_OFFLINE");
        params.settings.set_bool(lt::settings_pack::enable_dht, false);
        params.settings.set_bool(lt::settings_pack::enable_lsd, false);
        params.settings.set_bool(lt::settings_pack::enable_upnp, false);
        params.settings.set_bool(lt::settings_pack::enable_natpmp, false);
        params.settings.set_str(lt::settings_pack::listen_interfaces,
                                "127.0.0.1:" + std::to_string(port >= 1024 ? port : 0));
    }
#endif
    m_session = std::make_unique<lt::session>(std::move(params));

    // Torrents from last time, as they were, newest first.
    std::vector<lt::add_torrent_params> resumed;
    const QStringList saved = QDir(stateDir()).entryList({QStringLiteral("*.resume")}, QDir::Files);
    for (const QString &name : saved) {
        const QByteArray data = readSmall(stateDir() + QLatin1Char('/') + name, DownloadsData::MaxTorrentFile * 2);
        lt::error_code ec;
        lt::add_torrent_params atp = lt::read_resume_data({data.constData(), data.size()}, ec);
        if (ec || data.isEmpty()) {
            qWarning("downloads: can't read %s, skipped", qPrintable(name));
            continue;
        }
        resumed.push_back(std::move(atp));
    }
    std::sort(resumed.begin(), resumed.end(), [](const auto &a, const auto &b) { return a.added_time > b.added_time; });
    for (lt::add_torrent_params &atp : resumed) {
        m_order.append(hex(atp.info_hashes.get_best()));
        m_session->async_add_torrent(std::move(atp));
    }

    connect(&m_poll, &QTimer::timeout, this, &TorrentEngine::poll);
    m_poll.start(1000);
}

TorrentEngine::~TorrentEngine()
{
    blockSignals(true); // our owner may be half gone
    m_poll.stop();
    saveResume(true);
    for (QDeadlineTimer deadline(5000); m_pendingSaves > 0 && !deadline.hasExpired();) {
        m_session->wait_for_alert(lt::milliseconds(200));
        handleAlerts();
    }
    writeFile(stateDir() + QStringLiteral("/session.dat"), lt::write_session_params_buf(m_session->session_state()));
}

QString TorrentEngine::addMagnet(const QString &magnet)
{
    if (!DownloadsData::isMagnet(magnet))
        return tr("That isn't a magnet link: it should start with magnet:? and name a torrent.");
    lt::error_code ec;
    lt::add_torrent_params params = lt::parse_magnet_uri(magnet.toStdString(), ec);
    if (ec)
        return tr("That magnet link can't be read.");
    return add(params);
}

QString TorrentEngine::addTorrentFile(const QByteArray &data)
{
    if (data.isEmpty() || data.size() > DownloadsData::MaxTorrentFile)
        return tr("That isn't a torrent file OpenRave can read.");
    lt::error_code ec;
    lt::add_torrent_params params = lt::load_torrent_buffer({data.constData(), data.size()}, ec, lt::load_torrent_limits{});
    if (ec)
        return tr("That isn't a torrent file OpenRave can read.");
    return add(params);
}

QString TorrentEngine::add(lt::add_torrent_params &params)
{
    const QString id = hex(params.info_hashes.get_best());
    if (m_status.contains(id))
        return tr("That torrent is already in your downloads.");
    if (!QDir().mkpath(m_folder))
        return tr("Can't use the download folder %1. Pick another in Settings.").arg(m_folder);
    params.save_path = QDir::toNativeSeparators(m_folder).toStdString();
    // Shown at once, until libtorrent's first word on it.
    const QString name = params.ti ? QString::fromStdString(params.ti->name()) : QString::fromStdString(params.name);
    m_status.insert(id, QVariantMap{{"id", id}, {"name", name.isEmpty() ? id : name}, {"state", "metadata"},
                                    {"progress", 0}, {"size", 0}, {"done", 0}, {"down", 0}, {"up", 0}, {"eta", -1},
                                    {"seeds", 0}, {"peers", 0}, {"ratio", 0}, {"path", ""}, {"error", ""}});
    m_order.prepend(id); // newest first
    m_session->async_add_torrent(std::move(params));
    rebuild();
    return {};
}

void TorrentEngine::pause(const QString &id)
{
    if (auto h = m_handles.value(id); h.is_valid()) {
        h.unset_flags(lt::torrent_flags::auto_managed); // or the queue would start it again
        h.pause();
    }
}

void TorrentEngine::resume(const QString &id)
{
    if (auto h = m_handles.value(id); h.is_valid()) {
        m_stopped.remove(id);
        h.set_flags(lt::torrent_flags::auto_managed);
        h.resume();
    }
}

void TorrentEngine::remove(const QString &id, bool deleteFiles)
{
    if (!DownloadsData::isTorrentId(id) || !m_status.contains(id))
        return;
    if (auto h = m_handles.take(id); h.is_valid())
        m_session->remove_torrent(h, deleteFiles ? lt::session::delete_files : lt::remove_flags_t{});
    QFile::remove(stateDir() + QLatin1Char('/') + id + QStringLiteral(".resume"));
    m_status.remove(id);
    m_order.removeAll(id);
    m_stopped.remove(id);
    rebuild();
}

void TorrentEngine::setLimits(double ratio, int days)
{
    m_ratioLimit = ratio;
    m_seedDays = days;
}

void TorrentEngine::poll()
{
    handleAlerts();
    m_session->post_torrent_updates(); // a state_update_alert with what changed, next poll
    if (++m_ticks % 60 == 0)
        saveResume(false);
}

void TorrentEngine::saveResume(bool all)
{
    for (const auto &h : std::as_const(m_handles)) {
        if (h.is_valid() && (all || h.need_save_resume_data())) {
            h.save_resume_data(lt::torrent_handle::save_info_dict);
            ++m_pendingSaves;
        }
    }
}

void TorrentEngine::handleAlerts()
{
    std::vector<lt::alert *> alerts;
    m_session->pop_alerts(&alerts);
    bool changed = false;
    for (lt::alert *a : alerts) {
        if (auto *added = lt::alert_cast<lt::add_torrent_alert>(a)) {
            const QString id = hex(added->params.info_hashes.get_best());
            if (added->error) {
                m_status.remove(id);
                m_order.removeAll(id);
                changed = true;
                emit failed(tr("Couldn't add %1: %2").arg(QString::fromStdString(added->params.name),
                                                         QString::fromStdString(added->error.message())));
                continue;
            }
            m_handles.insert(id, added->handle);
            if (!QFile::exists(stateDir() + QLatin1Char('/') + id + QStringLiteral(".resume"))) {
                added->handle.save_resume_data(lt::torrent_handle::save_info_dict); // so a restart keeps it
                ++m_pendingSaves;
            }
        } else if (auto *update = lt::alert_cast<lt::state_update_alert>(a)) {
            for (const lt::torrent_status &st : update->status) {
                const QString id = hex(st.info_hashes.get_best());
                if (!m_handles.contains(id))
                    continue; // removed meanwhile
                const bool paused = bool(st.flags & lt::torrent_flags::paused);
                const bool finished = st.state == lt::torrent_status::seeding || st.state == lt::torrent_status::finished;
                const double ratio = DownloadsData::ratio(st.all_time_upload, st.all_time_download, st.total_wanted);
                if (finished && !paused && DownloadsData::seedingDone(ratio, st.seeding_duration.count(), m_ratioLimit, m_seedDays)) {
                    m_stopped.insert(id);
                    pause(id);
                }
                QString state;
                if (st.errc)
                    state = QStringLiteral("error");
                else if (st.state == lt::torrent_status::checking_files || st.state == lt::torrent_status::checking_resume_data)
                    state = QStringLiteral("checking");
                else if (paused)
                    state = m_stopped.contains(id) ? QStringLiteral("done")
                          : (st.flags & lt::torrent_flags::auto_managed) ? QStringLiteral("queued") : QStringLiteral("paused");
                else if (st.state == lt::torrent_status::downloading_metadata)
                    state = QStringLiteral("metadata");
                else
                    state = finished ? QStringLiteral("seeding") : QStringLiteral("downloading");
                const qint64 left = st.total_wanted - st.total_wanted_done;
                const QString name = QString::fromStdString(st.name);
                m_status.insert(id, QVariantMap{
                    {"id", id}, {"name", name.isEmpty() ? id : name}, {"state", state}, {"progress", double(st.progress)},
                    {"size", qint64(st.total_wanted)}, {"done", qint64(st.total_wanted_done)},
                    {"down", st.download_payload_rate}, {"up", st.upload_payload_rate},
                    {"eta", st.download_payload_rate > 0 && !finished ? left / st.download_payload_rate : -1},
                    {"seeds", st.num_seeds}, {"peers", qMax(0, st.num_peers - st.num_seeds)}, {"ratio", ratio},
                    {"path", name.isEmpty() ? QString() : QDir(QString::fromStdString(st.save_path)).filePath(name)},
                    {"error", st.errc ? QString::fromStdString(st.errc.message()) : QString()}});
                changed = true;
            }
        } else if (auto *saved = lt::alert_cast<lt::save_resume_data_alert>(a)) {
            --m_pendingSaves;
            const QString id = hex(saved->params.info_hashes.get_best());
            if (m_handles.contains(id)) // not for one removed meanwhile
                writeFile(stateDir() + QLatin1Char('/') + id + QStringLiteral(".resume"), lt::write_resume_data_buf(saved->params));
        } else if (lt::alert_cast<lt::save_resume_data_failed_alert>(a)) {
            --m_pendingSaves;
        } else if (auto *done = lt::alert_cast<lt::torrent_finished_alert>(a)) {
            done->handle.save_resume_data(lt::torrent_handle::save_info_dict); // finished: keep that
            ++m_pendingSaves;
        } else if (auto *meta = lt::alert_cast<lt::metadata_received_alert>(a)) {
            meta->handle.save_resume_data(lt::torrent_handle::save_info_dict); // the magnet's files, now known
            ++m_pendingSaves;
        }
    }
    if (changed)
        rebuild();
}

void TorrentEngine::rebuild()
{
    m_items.clear();
    for (const QString &id : std::as_const(m_order))
        if (m_status.contains(id))
            m_items.append(m_status.value(id));
    emit DownloadBackend::changed();
}
