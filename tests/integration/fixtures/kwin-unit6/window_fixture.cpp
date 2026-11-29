#include <QApplication>
#include <QDBusConnection>
#include <QDBusError>
#include <QFile>
#include <QMainWindow>
#include <QTextStream>
#include <QTimer>

#include <utility>

class FixtureRecorder final : public QObject
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.kde.KWMUnit6Probe")

public:
    explicit FixtureRecorder(QString outputPath, QObject *parent = nullptr)
        : QObject(parent)
        , m_outputPath(std::move(outputPath))
    {
    }

public Q_SLOTS:
    void record(const QString &json)
    {
        QFile output(m_outputPath);
        if (!output.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text))
        {
            qCritical("Could not append KWin fixture evidence.");
            QCoreApplication::exit(2);
            return;
        }
        QTextStream stream(&output);
        stream << json << Qt::endl;
        output.close();
        qInfo().noquote() << json;
        if (json.contains(QStringLiteral("\"phase\":\"complete\"")) ||
            json.contains(QStringLiteral("\"phase\":\"failed\"")))
        {
            QTimer::singleShot(250, qApp, &QCoreApplication::quit);
        }
    }

private:
    QString m_outputPath;
};

int main(int argc, char **argv)
{
    QApplication application(argc, argv);
    if (argc < 2 || argc > 3)
    {
        qCritical("Expected a JSONL evidence output path and optional --headless flag.");
        return 64;
    }
    const bool headless = argc == 3 && QString::fromLocal8Bit(argv[2]) == QStringLiteral("--headless");

    qInfo("Starting the isolated KWin Unit 6 fixture recorder.");
    QCoreApplication::setApplicationName(QStringLiteral("KWM Unit 6 Feasibility Fixture"));
    QGuiApplication::setDesktopFileName(QStringLiteral("org.example.kwm-unit6-fixture"));

    if (!headless)
    {
        auto *mainWindow = new QMainWindow;
        mainWindow->setObjectName(QStringLiteral("kwm-unit6-main"));
        mainWindow->setWindowTitle(QStringLiteral("KWM Unit 6 Feasibility Fixture Main"));
        mainWindow->resize(420, 300);
        mainWindow->show();

        auto *fixedWindow = new QMainWindow;
        fixedWindow->setObjectName(QStringLiteral("kwm-unit6-fixed"));
        fixedWindow->setWindowTitle(QStringLiteral("KWM Unit 6 Feasibility Fixture Fixed"));
        fixedWindow->setFixedSize(320, 240);
        fixedWindow->show();

        auto *ruleLockedWindow = new QMainWindow;
        ruleLockedWindow->setObjectName(QStringLiteral("kwm-unit6-rule-locked"));
        ruleLockedWindow->setWindowTitle(QStringLiteral("KWM Unit 6 Feasibility Fixture Rule-Locked"));
        ruleLockedWindow->resize(360, 240);
        ruleLockedWindow->show();
    }

    FixtureRecorder recorder(QString::fromLocal8Bit(argv[1]));
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected() ||
        !bus.registerService(QStringLiteral("org.kde.KWMUnit6Probe")) ||
        !bus.registerObject(QStringLiteral("/Probe"), &recorder, QDBusConnection::ExportAllSlots))
    {
        qCritical("Could not register the isolated KWin fixture D-Bus recorder: %s",
                  qPrintable(bus.lastError().message()));
        return 3;
    }

    qInfo("Registered isolated fixture D-Bus recorder and displayed two test windows.");
    return application.exec();
}

#include "window_fixture.moc"
