// Панель: островок «Автообработка файлов» — бросили файл, рядом с ним появилась копия в выбранном виде
#include "TaskbarWindow.h"

#include "Config.h"
#include "FileWorkHost.h"
#include "Lang.h"
#include "PanelMenu.h"
#include "PanelText.h"
#include "Settings.h"
#include "Shell.h"
#include "Theme.h"
#include "WaitLogic.h"

#include <QActionGroup>
#include <QFileIconProvider>
#include <QFileInfo>
#include <QPainter>
#include <QTimer>

namespace
{
constexpr int IconW = 28, KeepMs = 60000; // готовый файл столько можно утащить с островка

const QStringList& autoActions()
{
    static const QStringList list{QStringLiteral("wav"), QStringLiteral("mp3"), QStringLiteral("m4a"), QStringLiteral("flac"), QStringLiteral("jpg"),
                                  QStringLiteral("png"), QStringLiteral("mp4"), QStringLiteral("half")};
    return list;
}

QString actionName(const QString& a) { return a == QLatin1String("half") ? TXT("Сжать в 2 раза") : TXT("В %1").arg(FileWork::formatName(a)); }

FileWork::Job jobFor(const QString& a)
{
    if (a == QLatin1String("half"))
        return {FileWork::Act::Shrink, {}, 0, 0.5};
    FileWork::Pref p = FileWork::readPref(FileWork::prefFile(), FileWork::Kind::Audio); // битрейт — какой выбирали в окошке
    p.format = a;
    return FileWork::job(FileWork::Act::Convert, p, FileWork::Kind::Audio);
}
}

int TaskbarWindow::autoItemWidth() const
{
    if (TaskbarSide::on())
        return 44;
    const QFontMetrics top(textFont(Theme::Scale::FontSmall, true)), low(numFont(Theme::Scale::FontCaption, false));
    return IconW + qMax(96, qMax(top.horizontalAdvance(actionName(Settings::get().taskbarAuto)), low.horizontalAdvance(TXT("бросьте файл")))) + 8;
}

void TaskbarWindow::paintAuto(QPainter& p, const QRectF& r, const QColor& meta) const
{
    const QColor fg = Theme::TextColor.color();
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    if (m_autoOver)
    {
        QColor c = Theme::TileHover.color();
        c.setAlphaF(qMin(1.0f, c.alphaF() * 2));
        p.setPen(Qt::NoPen);
        p.setBrush(c);
        p.drawRoundedRect(r, plateRad(r), plateRad(r));
    }
    // Лист со стрелкой: файл на входе, файл на выходе
    const bool side = TaskbarSide::standing;
    const QPointF c(side ? r.center().x() - 1 : r.left() + 14, r.center().y());
    p.setPen(QPen(fg, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);
    p.drawPolyline(QPolygonF{c + QPointF(6, -1), c + QPointF(6, -4), c + QPointF(2, -8), c + QPointF(-6, -8), c + QPointF(-6, 8), c + QPointF(-1, 8)});
    p.drawLine(c + QPointF(-1, 4), c + QPointF(7, 4));
    p.drawPolyline(QPolygonF{c + QPointF(4, 1), c + QPointF(7, 4), c + QPointF(4, 7)});
    const bool busy = m_autoPermille >= 0;
    const QString& action = Settings::get().taskbarAuto;
    const QString top = busy ? QFileInfo(m_autoFile).fileName() : !m_autoMade.isEmpty() ? QFileInfo(m_autoMade).fileName() : actionName(action);
    const QString low = busy ? QStringLiteral("%1%").arg(m_autoPermille / 10) : !m_autoError.isEmpty() ? m_autoError : !m_autoMade.isEmpty() ? TXT("готово") : TXT("бросьте файл");
    if (!side)
        twoLines(p, QRectF(r.left() + IconW, r.top(), r.width() - IconW - 4, r.height()), textFont(Theme::Scale::FontSmall, true), numFont(Theme::Scale::FontCaption, false), top, low, meta);
    if (busy)
    {
        const QRectF line(r.left() + 6, r.bottom() - 2, r.width() - 12, 2);
        QColor track = fg;
        track.setAlpha(40);
        p.setPen(Qt::NoPen);
        p.setBrush(track);
        p.drawRoundedRect(line, 1, 1);
        p.setBrush(fg);
        p.drawRoundedRect(QRectF(line.topLeft(), QSizeF(qMax(2.0, line.width() * m_autoPermille / 1000), 2)), 1, 1);
    }
    p.restore();
}

void TaskbarWindow::setAutoOver(bool on)
{
    if (on == m_autoOver)
        return;
    m_autoOver = on;
    updateItem(QStringLiteral("auto"));
}

bool TaskbarWindow::autoReady() const { return !m_autoWork || !m_autoWork->working(); }

void TaskbarWindow::autoDrop(const QStringList& files)
{
    if (files.isEmpty() || !autoReady())
        return;
    if (!m_autoOff)
    {
        m_autoOff = new QTimer(this);
        m_autoOff->setSingleShot(true);
        connect(m_autoOff, &QTimer::timeout, this, [this] {
            m_autoMade.clear();
            m_autoError.clear();
            updateItem(QStringLiteral("auto"));
        });
    }
    if (!m_autoWork)
    {
        m_autoWork = new FileWorkHost(this);
        connect(m_autoWork, &FileWorkHost::progress, this, [this] {
            m_autoPermille = m_autoWork->permille();
            updateItem(QStringLiteral("auto"));
        });
        connect(m_autoWork, &FileWorkHost::finished, this, [this](const FileWork::Result& r) {
            m_autoPermille = -1;
            m_autoMade = r.made.value(r.made.size() - 1);
            m_autoError = r.error;
            m_autoOff->start(KeepMs);
            updateItem(QStringLiteral("auto"));
        });
    }
    m_autoOff->stop();
    m_autoMade.clear();
    m_autoError.clear();
    const FileWork::Job job = jobFor(Settings::get().taskbarAuto);
    QStringList fit;
    for (const QString& f : files)
        if (FileWork::suits(job, f, QFileInfo(f).size()))
            fit.append(f);
    if (fit.isEmpty())
    {
        m_autoError = TXT("не подходит");
        m_autoOff->start(4000);
    }
    else
    {
        m_autoFile = fit.first();
        m_autoWork->start(job, fit);
    }
    updateItem(QStringLiteral("auto"));
}

void TaskbarWindow::autoChoices(QMenu& m)
{
    auto* group = new QActionGroup(&m);
    for (const QString& a : autoActions())
    {
        QAction* act = m.addAction(actionName(a));
        act->setCheckable(true);
        act->setChecked(a == Settings::get().taskbarAuto);
        group->addAction(act);
        connect(act, &QAction::triggered, this, [this, a] {
            {
                FileLock lock;
                Settings& st = Settings::get();
                st.load();
                st.taskbarAuto = a;
                st.save();
            }
            tellOthers();
            reloadSettings();
        });
    }
}

void TaskbarWindow::autoMenu(int globalX)
{
    hideTip();
    PanelMenu m(flyLook(), this);
    if (!autoReady())
        connect(m.addAction(TXT("Отмена")), &QAction::triggered, this, [this] { m_autoWork->cancel(); });
    else if (!m_autoMade.isEmpty())
        connect(m.addAction(TXT("Показать в папке")), &QAction::triggered, this, [file = m_autoMade] { WinShell::showInFolder(file); });
    if (!m.isEmpty())
        m.addSeparator();
    autoChoices(m);
    execMenu(m, globalX);
}

bool TaskbarWindow::autoDrag()
{
    const QString file = m_autoMade;
    return !file.isEmpty() && dragFile(file, QFileIconProvider().icon(QFileInfo(file)).pixmap(32));
}

QString TaskbarWindow::autoTip() const
{
    if (m_autoPermille >= 0)
        return QFileInfo(m_autoFile).fileName();
    if (!m_autoError.isEmpty())
        return m_autoError;
    if (!m_autoMade.isEmpty())
        return TXT("Файл можно утащить мышью");
    return TXT("Бросьте сюда файл: копия появится рядом с ним");
}

void TaskbarWindow::setPreviewAuto(int state)
{
    m_autoOver = state == 1;
    m_autoPermille = state == 2 ? 420 : -1;
    m_autoFile = QStringLiteral("C:/demo/") + TXT("Трек") + QStringLiteral("_01.mp3");
    m_autoMade = state == 3 ? QStringLiteral("C:/demo/") + TXT("Трек") + QStringLiteral("_01.wav") : QString();
}
