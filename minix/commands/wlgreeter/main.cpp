/*
 * wlgreeter -- the login screen wlgreetd(8) shows.
 *
 * A full-screen wlr-layer-shell surface on the overlay layer that holds the
 * keyboard exclusively, so nothing else on the screen can be typed into while
 * it is up.  It knows nothing about passwords: it sends what is typed to
 * wlgreetd over the socket on fd 3 and shows the answer.
 *
 *	-> "login" NUL user NUL password NUL session NUL
 *	-> "reboot" NUL  |  "poweroff" NUL
 *	<- "ok\n"  |  "error <message>\n"
 *
 * The sessions to offer come from $WLGREET_SESSIONS, "id=Name;id=Name".
 * Run without fd 3 (for a look at it from a desktop session) it says so and
 * does nothing on login.
 */

#include <QApplication>
#include <QComboBox>
#include <QDateTime>
#include <QFile>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QLocalSocket>
#include <QPainter>
#include <QPushButton>
#include <QScreen>
#include <QTimer>
#include <QVBoxLayout>
#include <QWindow>

#include <LayerShellQt/Shell>
#include <LayerShellQt/Window>

#include <sys/stat.h>
#include <unistd.h>

static const char *const WALLPAPER_DIR = "/usr/share/wallpapers/Next/contents/images/";

class Greeter : public QWidget
{
public:
    Greeter()
    {
        loadWallpaper();

        auto *card = new QFrame(this);
        card->setObjectName(QStringLiteral("card"));
        card->setFixedWidth(380);

        m_clock = new QLabel(card);
        m_clock->setObjectName(QStringLiteral("clock"));
        m_clock->setAlignment(Qt::AlignCenter);
        m_date = new QLabel(card);
        m_date->setAlignment(Qt::AlignCenter);

        char host[256] = "";
        gethostname(host, sizeof(host) - 1);
        auto *hostLabel = new QLabel(QString::fromLocal8Bit(host), card);
        hostLabel->setObjectName(QStringLiteral("host"));
        hostLabel->setAlignment(Qt::AlignCenter);

        m_user = new QLineEdit(card);
        m_user->setPlaceholderText(QStringLiteral("Username"));
        m_pass = new QLineEdit(card);
        m_pass->setPlaceholderText(QStringLiteral("Password"));
        m_pass->setEchoMode(QLineEdit::Password);

        m_session = new QComboBox(card);
        const QStringList entries = qEnvironmentVariable("WLGREET_SESSIONS").split(QLatin1Char(';'), Qt::SkipEmptyParts);
        for (const QString &e : entries) {
            const int eq = e.indexOf(QLatin1Char('='));
            if (eq > 0)
                m_session->addItem(e.mid(eq + 1), e.left(eq));
        }
        if (m_session->count() == 0)
            m_session->addItem(QStringLiteral("KDE Plasma"), QStringLiteral("plasma"));

        m_login = new QPushButton(QStringLiteral("Log in"), card);
        m_login->setDefault(true);

        m_status = new QLabel(card);
        m_status->setObjectName(QStringLiteral("status"));
        m_status->setAlignment(Qt::AlignCenter);
        m_status->setWordWrap(true);

        auto *v = new QVBoxLayout(card);
        v->setContentsMargins(28, 24, 28, 24);
        v->setSpacing(10);
        v->addWidget(m_clock);
        v->addWidget(m_date);
        v->addSpacing(8);
        v->addWidget(hostLabel);
        v->addSpacing(4);
        v->addWidget(m_user);
        v->addWidget(m_pass);
        v->addWidget(m_session);
        v->addWidget(m_login);
        v->addWidget(m_status);

        auto *restart = new QPushButton(QStringLiteral("Restart"), this);
        auto *poweroff = new QPushButton(QStringLiteral("Shut down"), this);
        restart->setObjectName(QStringLiteral("power"));
        poweroff->setObjectName(QStringLiteral("power"));

        auto *bottom = new QHBoxLayout;
        bottom->addStretch();
        bottom->addWidget(restart);
        bottom->addWidget(poweroff);

        auto *outer = new QVBoxLayout(this);
        outer->setContentsMargins(24, 24, 24, 24);
        outer->addStretch();
        outer->addWidget(card, 0, Qt::AlignCenter);
        outer->addStretch();
        outer->addLayout(bottom);

        setStyleSheet(QStringLiteral(
            "QFrame#card { background: rgba(255,255,255,215); border-radius: 12px; }"
            "QLabel { color: #232629; font-size: 11pt; }"
            "QLabel#clock { font-size: 34pt; font-weight: 300; }"
            "QLabel#host { color: #4d5257; }"
            "QLabel#status { color: #da4453; }"
            "QLineEdit, QComboBox { padding: 7px; font-size: 11pt; border: 1px solid #bdc3c7;"
            "  border-radius: 5px; background: white; color: #232629; }"
            "QLineEdit:focus { border-color: #3daee9; }"
            "QPushButton { padding: 8px; font-size: 11pt; border-radius: 5px; border: none;"
            "  background: #3daee9; color: white; }"
            "QPushButton:disabled { background: #93cee9; }"
            "QPushButton#power { background: rgba(0,0,0,110); padding: 7px 14px; }"));

        connect(m_user, &QLineEdit::returnPressed, m_pass, qOverload<>(&QWidget::setFocus));
        connect(m_pass, &QLineEdit::returnPressed, this, &Greeter::submit);
        connect(m_login, &QPushButton::clicked, this, &Greeter::submit);
        connect(restart, &QPushButton::clicked, this, [this] { request(QByteArrayLiteral("reboot")); });
        connect(poweroff, &QPushButton::clicked, this, [this] { request(QByteArrayLiteral("poweroff")); });

        auto *tick = new QTimer(this);
        connect(tick, &QTimer::timeout, this, &Greeter::updateClock);
        tick->start(1000);
        updateClock();

        connectDaemon();
        m_user->setFocus();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        if (m_wallpaper.isNull()) {
            QLinearGradient g(0, 0, width(), height());
            g.setColorAt(0, QColor(0x2a, 0x2e, 0x5a));
            g.setColorAt(1, QColor(0x8e, 0x3b, 0x6b));
            p.fillRect(rect(), g);
            return;
        }
        /* Cover the screen, cropping what does not fit. */
        const QSize scaled = m_wallpaper.size().scaled(size(), Qt::KeepAspectRatioByExpanding);
        const QRect target((width() - scaled.width()) / 2, (height() - scaled.height()) / 2, scaled.width(), scaled.height());
        p.drawImage(target, m_wallpaper);
    }

private:
    void loadWallpaper()
    {
        /* The image closest in size to the screen; the screen is not known
           yet, so take the primary screen's size. */
        const QSize want = QGuiApplication::primaryScreen() ? QGuiApplication::primaryScreen()->size() : QSize(1280, 800);
        const QString exact = QStringLiteral("%1%2x%3.png").arg(QLatin1String(WALLPAPER_DIR)).arg(want.width()).arg(want.height());
        if (m_wallpaper.load(exact))
            return;
        m_wallpaper.load(QLatin1String(WALLPAPER_DIR) + QStringLiteral("1920x1080.png"));
    }

    void updateClock()
    {
        const QDateTime now = QDateTime::currentDateTime();
        m_clock->setText(now.toString(QStringLiteral("HH:mm")));
        m_date->setText(QLocale().toString(now.date(), QLocale::LongFormat));
    }

    void connectDaemon()
    {
        struct stat st;
        if (fstat(3, &st) == -1 || !S_ISSOCK(st.st_mode)) {
            m_status->setText(QStringLiteral("Not started by wlgreetd: logins are disabled."));
            return;
        }
        m_sock = new QLocalSocket(this);
        m_sock->setSocketDescriptor(3, QLocalSocket::ConnectedState, QIODevice::ReadWrite);
        connect(m_sock, &QLocalSocket::readyRead, this, &Greeter::answer);
        connect(m_sock, &QLocalSocket::disconnected, qApp, &QApplication::quit);
    }

    void setBusy(bool busy)
    {
        m_user->setEnabled(!busy);
        m_pass->setEnabled(!busy);
        m_session->setEnabled(!busy);
        m_login->setEnabled(!busy);
    }

    void request(const QByteArray &what)
    {
        if (!m_sock)
            return;
        m_sock->write(what + '\0');
        m_sock->flush();
        setBusy(true);
        m_status->setText(QString());
    }

    void submit()
    {
        if (!m_sock || !m_login->isEnabled())
            return;
        if (m_user->text().isEmpty()) {
            m_user->setFocus();
            return;
        }
        QByteArray msg = QByteArrayLiteral("login");
        msg += '\0';
        msg += m_user->text().toUtf8() + '\0';
        msg += m_pass->text().toUtf8() + '\0';
        msg += m_session->currentData().toString().toUtf8() + '\0';
        m_sock->write(msg);
        m_sock->flush();
        msg.fill('\0');
        setBusy(true);
        m_status->setText(QStringLiteral("Logging in…"));
        m_status->setStyleSheet(QStringLiteral("color: #4d5257;"));
    }

    void answer()
    {
        while (m_sock->canReadLine()) {
            const QString line = QString::fromUtf8(m_sock->readLine()).trimmed();
            if (line == QLatin1String("ok")) {
                m_pass->clear();
                m_status->setStyleSheet(QStringLiteral("color: #4d5257;"));
                m_status->setText(QStringLiteral("Starting %1…").arg(m_session->currentText()));
                /* Let that paint, then get out of the way. */
                QTimer::singleShot(200, qApp, &QApplication::quit);
                return;
            }
            m_status->setStyleSheet(QStringLiteral("color: #da4453;"));
            m_status->setText(line.startsWith(QLatin1String("error ")) ? line.mid(6) : line);
            m_pass->clear();
            setBusy(false);
            m_pass->setFocus();
        }
    }

    QImage m_wallpaper;
    QLabel *m_clock, *m_date, *m_status;
    QLineEdit *m_user, *m_pass;
    QComboBox *m_session;
    QPushButton *m_login;
    QLocalSocket *m_sock = nullptr;
};

int main(int argc, char **argv)
{
    /* wlgreetd hands us a bare environment; the rest is Qt's business. */
    qputenv("QT_QPA_PLATFORM", "wayland");
    if (!qEnvironmentVariableIsSet("QT_PLUGIN_PATH"))
        qputenv("QT_PLUGIN_PATH", "/usr/plugins");
    if (!qEnvironmentVariableIsSet("QT_QPA_FONTDIR"))
        qputenv("QT_QPA_FONTDIR", "/usr/share/fonts/TTF");
    if (!qEnvironmentVariableIsSet("LANG"))
        qputenv("LANG", "en_US.UTF-8");
    /* Our one window is a layer surface, not an application window. */
    LayerShellQt::Shell::useLayerShell();

    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("wlgreeter"));

    Greeter g;
    g.setAttribute(Qt::WA_TranslucentBackground, false);
    if (QScreen *screen = QGuiApplication::primaryScreen())
        g.resize(screen->size());
    g.winId(); /* create the QWindow so it can be made a layer surface */
    if (auto *lw = LayerShellQt::Window::get(g.windowHandle())) {
        lw->setLayer(LayerShellQt::Window::LayerOverlay);
        lw->setAnchors(LayerShellQt::Window::Anchors(LayerShellQt::Window::AnchorTop | LayerShellQt::Window::AnchorBottom
                                                     | LayerShellQt::Window::AnchorLeft | LayerShellQt::Window::AnchorRight));
        lw->setExclusiveZone(-1);
        lw->setKeyboardInteractivity(LayerShellQt::Window::KeyboardInteractivityExclusive);
        lw->setScope(QStringLiteral("wlgreeter"));
    }
    g.show();
    return app.exec();
}
