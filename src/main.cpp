#include <QDirIterator>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQuickWindow>
#include <QTimer>

int main(int argc, char *argv[])
{
    QGuiApplication app(argc, argv);
    app.setApplicationName("OpenRave");
    app.setOrganizationName("OpenRave"); // where QML Settings (username) are stored

    // The bundled UI font (Theme.fontFamily); without it Qt falls back to the system font.
    for (QDirIterator it(QStringLiteral(":/src/fonts"), {QStringLiteral("*.ttf")}); it.hasNext();) {
        if (QFontDatabase::addApplicationFont(it.next()) < 0)
            qWarning("could not load font %s", qPrintable(it.filePath()));
    }

    QQmlApplicationEngine engine;
    QObject::connect(&engine, &QQmlApplicationEngine::objectCreationFailed,
                     &app, [] { QCoreApplication::exit(1); }, Qt::QueuedConnection);
    engine.loadFromModule("OpenRave", "Main");

#ifndef NDEBUG
    // Dev aid (debug builds only): OPENRAVE_GRAB=<file.png> saves the window after it settles, then quits.
    // Lets UI changes be checked without screen-recording permission.
    if (const QString grab = qEnvironmentVariable("OPENRAVE_GRAB"); !grab.isEmpty()) {
        QTimer::singleShot(3000, &app, [&engine, grab] {
            const auto roots = engine.rootObjects();
            auto *window = roots.isEmpty() ? nullptr : qobject_cast<QQuickWindow *>(roots.first());
            const bool saved = window && window->grabWindow().save(grab);
            QCoreApplication::exit(saved ? 0 : 1);
        });
    }
#endif

    return app.exec();
}
