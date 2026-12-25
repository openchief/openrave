#include "AppHome.h"
#include "CacheTrim.h"
#include "Features.h"
#ifdef OPENRAVE_LIBRARY
#include "ArtworkProvider.h"
#endif
#ifdef OPENRAVE_HOOKS
#include "DevHooks.h"
#endif

#include <QDirIterator>
#include <QThreadPool>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QIcon>
#include <QQmlApplicationEngine>
#include <QQuickWindow>
#include <QSurfaceFormat>
#include <clocale>
#ifdef Q_OS_WIN
#include <windows.h>
#endif

int main(int argc, char *argv[])
{
    // libmpv renders through OpenGL (MpvPlayer), so the scene graph must use it too, not Metal/D3D/Vulkan.
    QQuickWindow::setGraphicsApi(QSGRendererInterface::OpenGL);
#ifdef Q_OS_MACOS
    QSurfaceFormat format; // macOS only gives a modern GL as a 3.2+ core profile; the default is legacy 2.1
    format.setVersion(4, 1);
    format.setProfile(QSurfaceFormat::CoreProfile);
    QSurfaceFormat::setDefaultFormat(format);
#endif
    QGuiApplication app(argc, argv);
    std::setlocale(LC_NUMERIC, "C"); // libmpv refuses to start otherwise (it parses numbers itself)
    app.setApplicationName("OpenRave");
    app.setWindowIcon(QIcon(QStringLiteral(":/src/assets/app-icon/app-icon.svg"))); // title bars and taskbars; macOS uses the bundle's .icns

    // The bundled UI font (Theme.fontFamily); without it Qt falls back to the system font.
    for (QDirIterator it(QStringLiteral(":/src/assets/fonts"), {QStringLiteral("*.ttf")}); it.hasNext();) {
        if (QFontDatabase::addApplicationFont(it.next()) < 0)
            qWarning("could not load font %s", qPrintable(it.filePath()));
    }

    // Everything we save lives in ~/.openrave (or $OPENRAVE_HOME): settings, favourites, caches.
    if (!AppHome::ensure())
        qWarning("could not create %s; settings won't be saved", qPrintable(AppHome::path()));
    QThreadPool::globalInstance()->start([home = AppHome::path()] { CacheTrim::run(home); }); // old cache files go

    QQmlApplicationEngine engine;
#ifdef OPENRAVE_LIBRARY
    engine.addImageProvider(QStringLiteral("art"), new ArtworkProvider); // TMDB artwork and IPTV logos, cached on disk; the engine owns it
#endif
    engine.setInitialProperties({{QStringLiteral("configFile"), QUrl::fromLocalFile(AppHome::configFile())}});
    QObject::connect(&engine, &QQmlApplicationEngine::objectCreationFailed,
                     &app, [] { QCoreApplication::exit(1); }, Qt::QueuedConnection);
    engine.loadFromModule("OpenRave", "Main");

    // No working OpenGL (some VMs and remote desktops; Windows falls back to Qt's software OpenGL when it ships
    // opengl32sw.dll): the window can't draw anything, so say why instead of showing a blank window or nothing.
    if (auto *window = engine.rootObjects().isEmpty() ? nullptr : qobject_cast<QQuickWindow *>(engine.rootObjects().first())) {
        QObject::connect(window, &QQuickWindow::sceneGraphError, &app, [](QQuickWindow::SceneGraphError, const QString &why) {
            const QString text = QStringLiteral("OpenRave needs OpenGL to show its window and video, and it couldn't start:\n\n") + why;
            qCritical("%s", qPrintable(text));
#ifdef Q_OS_WIN
            MessageBoxW(nullptr, reinterpret_cast<const wchar_t *>(text.utf16()), L"OpenRave", MB_ICONERROR);
#endif
            QCoreApplication::exit(1);
        });
    }

#ifdef OPENRAVE_HOOKS
    DevHooks::run(engine); // opt-in builds only: screenshots and scripted watch parties (DevHooks.h)
#endif

    return app.exec();
}
