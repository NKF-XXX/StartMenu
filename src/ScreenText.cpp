#include "ScreenText.h"

#include "Lang.h"
#include "Shell.h"
#include "Theme.h"

#include <QApplication>
#include <QClipboard>
#include <QCursor>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPointer>
#include <QScreen>
#include <QTimer>
#include <QWidget>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <thread>

#include <windows.h>
#include <dwmapi.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Globalization.h>
#include <winrt/Windows.Graphics.Imaging.h>
#include <winrt/Windows.Media.Ocr.h>
#include <winrt/Windows.Storage.Streams.h>

namespace
{
constexpr int MinDrag = 6;          // меньше — это щелчок, а не выделение
constexpr int Pad = 16;             // поля вокруг вырезки: впритык обрезанный текст распознаётся хуже
constexpr int CloseDelayMs = 350;   // меню и окошки должны успеть погаснуть до снимка
constexpr int PlateMs = 2800;
constexpr int CopiedMs = 7000;      // итог с текстом: успеть прочитать
constexpr int PlateLines = 6;

bool cjk(QChar c)
{
    const ushort u = c.unicode();
    return (u >= 0x3000 && u <= 0x30FF) || (u >= 0x3400 && u <= 0x9FFF) || (u >= 0xF900 && u <= 0xFAFF) || (u >= 0xFF00 && u <= 0xFF60);
}

// Затемнённый снимок с рамкой выделения
void paintOverlay(QPainter& p, const QRect& area, const QPixmap& shot, const QRect& sel, const QString& hint)
{
    p.drawPixmap(area, shot);
    p.fillRect(area, Theme::Overlay.color());
    const QColor line = Theme::onFill(QColor(0, 0, 0));
    if (!sel.isEmpty())
    {
        const qreal k = shot.width() / qreal(area.width());
        p.drawPixmap(QRectF(sel), shot, QRectF(sel.x() * k, sel.y() * k, sel.width() * k, sel.height() * k));
        p.setPen(QPen(line, 1));
        p.setBrush(Qt::NoBrush);
        p.drawRect(QRectF(sel).adjusted(-0.5, -0.5, 0.5, 0.5));
        return;
    }
    QFont f = QApplication::font();
    f.setPixelSize(Theme::Scale::FontBody);
    const QFontMetrics fm(f);
    const QRectF plate(area.center().x() - fm.horizontalAdvance(hint) / 2.0 - Theme::Scale::Space4, area.top() + Theme::Scale::Space5,
                       fm.horizontalAdvance(hint) + 2 * Theme::Scale::Space4, 36);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(Theme::PanelBorder.color(), 1));
    p.setBrush(Theme::Surface::flyout());
    p.drawRoundedRect(plate, Theme::Scale::RadiusTile, Theme::Scale::RadiusTile);
    p.setFont(f);
    p.setPen(Theme::TextColor.color());
    p.drawText(plate, Qt::AlignCenter, hint);
}

QString hintText() { return TXT("Обведите текст мышью — он скопируется · Esc — отмена"); }

// Маленькая плашка с итогом возле выделения; фокус не берёт
class Plate : public QWidget
{
public:
    Plate()
        : QWidget(nullptr, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::WindowDoesNotAcceptFocus)
    {
        setAttribute(Qt::WA_TranslucentBackground);
        setAttribute(Qt::WA_ShowWithoutActivating);
    }

    void set(const QString& title, const QString& text)
    {
        m_title = title;
        m_lines = text.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
        if (m_lines.size() > PlateLines)
        {
            m_lines.resize(PlateLines);
            m_lines.last() = QStringLiteral("…");
        }
        const QFontMetrics tm(font(true)), sm(font(false));
        int w = tm.horizontalAdvance(title);
        for (const QString& l : std::as_const(m_lines))
            w = std::max(w, sm.horizontalAdvance(l));
        resize(std::clamp(w, 120, 420) + 2 * Theme::Scale::Space4 + 2, m_lines.isEmpty() ? 40 : 40 + LineH * int(m_lines.size()));
        update();
    }

    // Под выделением, а не помещается — над ним; всегда целиком на экране
    void showAt(const QRect& selection, const QRect& screen)
    {
        const int gap = Theme::Scale::Space2;
        int y = selection.bottom() + 1 + gap;
        if (y + height() > screen.bottom() - gap)
            y = selection.top() - gap - height();
        move(std::clamp(selection.left(), screen.left() + gap, std::max(screen.left() + gap, screen.right() - gap - width())),
             std::clamp(y, screen.top() + gap, std::max(screen.top() + gap, screen.bottom() - gap - height())));
        show();
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing);
        QColor back = Theme::Surface::flyout();
        p.setPen(QPen(Theme::PanelBorder.color(), 1));
        p.setBrush(back);
        p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), Theme::Scale::RadiusTile, Theme::Scale::RadiusTile);
        const QRect in = rect().adjusted(Theme::Scale::Space4, 0, -Theme::Scale::Space4, 0);
        p.setFont(font(true));
        p.setPen(Theme::TextColor.color());
        p.drawText(m_lines.isEmpty() ? in : QRect(in.left(), 9, in.width(), 20), Qt::AlignLeft | Qt::AlignVCenter, m_title);
        if (m_lines.isEmpty())
            return;
        p.setFont(font(false));
        p.setPen(Theme::metaText());
        for (int i = 0; i < m_lines.size(); ++i)
            p.drawText(QRect(in.left(), 30 + i * LineH, in.width(), LineH), Qt::AlignLeft | Qt::AlignVCenter, QFontMetrics(font(false)).elidedText(m_lines[i], Qt::ElideRight, in.width()));
    }
    void mousePressEvent(QMouseEvent*) override { qApp->quit(); }

private:
    static QFont font(bool bold)
    {
        QFont f = QApplication::font();
        f.setPixelSize(bold ? Theme::Scale::FontBody : Theme::Scale::FontSmall);
        f.setWeight(bold ? QFont::DemiBold : QFont::Normal);
        return f;
    }
    static constexpr int LineH = 18;
    QString m_title;
    QStringList m_lines;
};

// Окно поверх экрана: тянем прямоугольник. Esc и правый щелчок отменяют
class Overlay : public QWidget
{
public:
    Overlay(const QPixmap& shot, std::function<void(const QRect&)> done)
        : QWidget(nullptr, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint)
        , m_shot(shot)
        , m_done(std::move(done))
    {
        setCursor(Qt::CrossCursor);
        setAttribute(Qt::WA_OpaquePaintEvent);
        // Окно могло не получить клавиатуру — Esc ловим и опросом
        m_esc.setInterval(40);
        connect(&m_esc, &QTimer::timeout, this, [this] {
            if (GetAsyncKeyState(VK_ESCAPE) & 0x8000)
                finish({});
        });
        m_esc.start();
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        paintOverlay(p, rect(), m_shot, m_sel, hintText());
    }
    void mousePressEvent(QMouseEvent* e) override
    {
        if (e->button() != Qt::LeftButton)
            return;
        m_drag = true;
        m_from = e->position().toPoint();
        m_sel = {};
        update();
    }
    void mouseMoveEvent(QMouseEvent* e) override
    {
        if (!m_drag)
            return;
        const QPoint to = e->position().toPoint();
        m_sel = QRect(QPoint(std::min(m_from.x(), to.x()), std::min(m_from.y(), to.y())),
                      QSize(std::abs(to.x() - m_from.x()), std::abs(to.y() - m_from.y()))).intersected(rect());
        update();
    }
    void mouseReleaseEvent(QMouseEvent* e) override
    {
        // Правый щелчок отменяет по отпусканию: иначе меню получило бы окно под нами
        if (e->button() == Qt::RightButton)
            return finish({});
        if (e->button() != Qt::LeftButton || !m_drag)
            return;
        m_drag = false;
        if (m_sel.width() >= MinDrag && m_sel.height() >= MinDrag)
            return finish(m_sel);
        m_sel = {};
        update();
    }
    void keyPressEvent(QKeyEvent* e) override
    {
        if (e->key() == Qt::Key_Escape)
            finish({});
    }
    void changeEvent(QEvent* e) override
    {
        // Ушли в другое окно (Alt+Tab, щелчок на другом мониторе) — отмена
        if (e->type() == QEvent::ActivationChange)
        {
            if (isActiveWindow())
                m_wasActive = true;
            else if (m_wasActive)
                QTimer::singleShot(0, this, [this] { finish({}); });
        }
        QWidget::changeEvent(e);
    }

private:
    void finish(const QRect& sel)
    {
        if (m_finished)
            return;
        m_finished = true;
        m_esc.stop();
        hide();
        m_done(sel);
    }
    QPixmap m_shot;
    std::function<void(const QRect&)> m_done;
    QTimer m_esc;
    QPoint m_from;
    QRect m_sel;
    bool m_drag = false, m_finished = false, m_wasActive = false;
};

// Увеличенная вырезка с полями цвета угла
QImage prepare(const QImage& crop, int limit)
{
    const qreal k = ScreenText::upscale(crop.size() + QSize(2 * Pad, 2 * Pad), limit);
    QImage padded(crop.size() + QSize(2 * Pad, 2 * Pad), QImage::Format_RGB32);
    padded.fill(crop.pixelColor(0, 0));
    {
        QPainter p(&padded);
        p.drawImage(QRect(QPoint(Pad, Pad), crop.size()), crop);
    }
    return padded.scaled(padded.size() * k, Qt::IgnoreAspectRatio, Qt::SmoothTransformation).convertToFormat(QImage::Format_RGB32);
}
}

namespace ScreenText
{
QString joinLines(const QList<QStringList>& lines)
{
    QStringList out;
    for (const QStringList& words : lines)
    {
        QString line;
        for (const QString& w : words)
        {
            if (w.isEmpty())
                continue;
            // Windows делит японский и китайский на «слова» — пробел между ними не нужен
            if (!line.isEmpty() && !(cjk(line.back()) && cjk(w.front())))
                line += QLatin1Char(' ');
            line += w;
        }
        if (!line.isEmpty())
            out << line;
    }
    return out.join(QLatin1Char('\n'));
}

QRect toPixels(const QRectF& selection, qreal scale, const QSize& image)
{
    const int left = int(std::floor(selection.left() * scale)), top = int(std::floor(selection.top() * scale));
    const int right = int(std::ceil((selection.left() + selection.width()) * scale)), bottom = int(std::ceil((selection.top() + selection.height()) * scale));
    return QRect(left, top, right - left, bottom - top).intersected(QRect(QPoint(0, 0), image));
}

qreal upscale(const QSize& crop, int limit)
{
    const int side = std::max(crop.width(), crop.height());
    return side <= 0 ? 1.0 : std::min(2.0, limit / qreal(side));
}

Result recognize(const QImage& crop)
{
    using namespace winrt::Windows::Graphics::Imaging;
    using winrt::Windows::Media::Ocr::OcrEngine;
    Result out;
    if (crop.isNull())
        return out;
    try
    {
        const auto engine = OcrEngine::TryCreateFromUserProfileLanguages();
        if (!engine)
            return out;
        out.engine = true;
        out.language = QString::fromStdWString(std::wstring(engine.RecognizerLanguage().LanguageTag()));
        const QImage img = prepare(crop, int(OcrEngine::MaxImageDimension()));
        winrt::Windows::Storage::Streams::DataWriter writer;
        writer.WriteBytes(winrt::array_view<const uint8_t>(img.constBits(), img.constBits() + img.sizeInBytes()));
        const auto bitmap = SoftwareBitmap::CreateCopyFromBuffer(writer.DetachBuffer(), BitmapPixelFormat::Bgra8, img.width(), img.height(),
                                                                 BitmapAlphaMode::Ignore);
        QList<QStringList> lines;
        for (const auto& line : engine.RecognizeAsync(bitmap).get().Lines())
        {
            QStringList words;
            for (const auto& word : line.Words())
                words << QString::fromStdWString(std::wstring(word.Text()));
            lines << words;
        }
        out.text = joinLines(lines);
    }
    catch (const winrt::hresult_error& e)
    {
        WinShell::log(QStringLiteral("текст с экрана: ошибка распознавания 0x%1").arg(uint(e.code()), 8, 16, QLatin1Char('0')));
    }
    return out;
}

int run()
{
    QApplication::setQuitOnLastWindowClosed(false);
    QImage image;                 // только в памяти
    std::unique_ptr<Overlay> overlay;
    Plate plate;
    std::thread worker;
    std::atomic<bool> recognizing{false};

    QTimer::singleShot(CloseDelayMs, qApp, [&] {
        const QScreen* screen = QGuiApplication::screenAt(QCursor::pos());
        if (!screen)
            screen = QGuiApplication::primaryScreen();
        if (!screen)
            return qApp->quit();
        DwmFlush();
        const QPixmap shot = const_cast<QScreen*>(screen)->grabWindow(0);
        if (shot.isNull())
            return qApp->quit();
        image = shot.toImage();
        image.setDevicePixelRatio(1);
        const QRect geo = screen->geometry();
        overlay = std::make_unique<Overlay>(shot, [&, geo](const QRect& sel) {
            if (sel.isEmpty())
                return qApp->quit();
            const QRect px = toPixels(QRectF(sel), image.width() / qreal(geo.width()), image.size());
            const QImage crop = image.copy(px);
            image = {};
            const QRect at = sel.translated(geo.topLeft());
            plate.set(TXT("Распознаю…"), {});
            plate.showAt(at, geo);
            QTimer::singleShot(20000, qApp, &QCoreApplication::quit); // распознавание зависло — не висим вместе с ним
            recognizing = true;
            worker = std::thread([&plate, &recognizing, crop, at, geo] {
                winrt::init_apartment();
                const Result r = recognize(crop);
                winrt::uninit_apartment();
                QMetaObject::invokeMethod(qApp, [&plate, r, at, geo] {
                    if (!r.engine)
                        plate.set(TXT("Распознавание недоступно"), TXT("В Windows не установлен язык с распознаванием текста"));
                    else if (r.text.isEmpty())
                        plate.set(TXT("Текст не найден"), {});
                    else
                    {
                        QGuiApplication::clipboard()->setText(r.text);
                        plate.set(TXT("Скопировано — вставьте через Ctrl+V"), r.text);
                    }
                    plate.showAt(at, geo);
                    QTimer::singleShot(r.text.isEmpty() ? PlateMs : CopiedMs, qApp, &QCoreApplication::quit);
                }, Qt::QueuedConnection);
                recognizing = false;
            });
        });
        overlay->setGeometry(geo);
        overlay->show();
        overlay->setGeometry(geo); // на мониторе с другим масштабом первый размер Windows пересчитывает
        WinShell::forceForeground(overlay.get());
        overlay->setFocus();
    });
    const int code = QApplication::exec();
    // Щёлкнули по плашке или распознавание зависло: поток ещё работает — выходим сразу, пока он не тронул разрушенное
    if (recognizing)
        ExitProcess(UINT(code));
    if (worker.joinable())
        worker.join();
    return code;
}

bool shot(const QString& path)
{
    QImage back(900, 420, QImage::Format_RGB32);
    back.fill(QColor(250, 250, 250));
    {
        QPainter p(&back);
        QFont f = QApplication::font();
        f.setPixelSize(18);
        p.setFont(f);
        p.setPen(QColor(20, 20, 20));
        for (int i = 0; i < 9; ++i)
            p.drawText(60, 110 + i * 32, QStringLiteral("StartMenu 2026 — sample text on the screen, line %1").arg(i + 1));
    }
    QImage out(900, 780, QImage::Format_RGB32);
    out.fill(Theme::Surface::window());
    QPainter p(&out);
    paintOverlay(p, QRect(0, 0, 900, 420), QPixmap::fromImage(back), {}, hintText());
    p.translate(0, 424);
    paintOverlay(p, QRect(0, 0, 900, 260), QPixmap::fromImage(back.copy(0, 0, 900, 260)), QRect(52, 90, 420, 66), hintText());
    p.resetTransform();
    Plate plate;
    const auto draw = [&](const QString& title, const QString& text, QPoint at) {
        plate.set(title, text);
        p.drawPixmap(at, plate.grab());
    };
    draw(TXT("Скопировано — вставьте через Ctrl+V"), QStringLiteral("StartMenu 2026 — sample text on the screen, line 1\nStartMenu 2026 — sample text on the screen, line 2"), {20, 690});
    draw(TXT("Текст не найден"), {}, {480, 696});
    draw(TXT("Распознаю…"), {}, {680, 696});
    p.end();
    return out.save(path);
}

QStringList selfTest()
{
    QStringList bad;
    const auto check = [&bad](bool ok, const char* what) {
        if (!ok)
            bad << QStringLiteral("текст с экрана: ") + QString::fromUtf8(what);
    };
    check(joinLines({{QStringLiteral("Привет,"), QStringLiteral("мир")}, {}, {QStringLiteral("2026")}}) == QStringLiteral("Привет, мир\n2026"),
          "слова строк собираются в текст");
    check(joinLines({{QStringLiteral("電"), QStringLiteral("気"), QStringLiteral("PC")}}) == QStringLiteral("電気 PC"), "иероглифы без пробелов");
    check(toPixels(QRectF(10, 20, 100, 40), 1.25, {2560, 1440}) == QRect(12, 25, 126, 50), "рамка в пикселях при 125 %");
    check(toPixels(QRectF(1, 1, 3, 3), 1.5, {2560, 1440}) == QRect(1, 1, 5, 5), "рамка в пикселях при 150 %");
    check(toPixels(QRectF(1900, 1000, 100, 100), 1.5, {2880, 1620}) == QRect(2850, 1500, 30, 120), "рамка не выходит за снимок");
    check(upscale({300, 100}, 2600) == 2.0 && upscale({2000, 100}, 2600) == 1.3 && upscale({5200, 100}, 2600) == 0.5, "увеличение в пределах распознавателя");

    Result r;
    std::thread([&r] { // распознавание — не из потока окна
        winrt::init_apartment();
        QString tag;
        try
        {
            if (const auto e = winrt::Windows::Media::Ocr::OcrEngine::TryCreateFromUserProfileLanguages())
                tag = QString::fromStdWString(std::wstring(e.RecognizerLanguage().LanguageTag()));
        }
        catch (const winrt::hresult_error&)
        {
        }
        if (!tag.isEmpty())
        {
            const bool ru = tag.startsWith(QLatin1String("ru"));
            QImage img(360, 70, QImage::Format_RGB32);
            img.fill(Qt::white);
            {
                QPainter p(&img);
                QFont f(QStringLiteral("Segoe UI"));
                f.setPixelSize(28);
                p.setFont(f);
                p.setPen(Qt::black);
                p.drawText(img.rect(), Qt::AlignCenter, ru ? QStringLiteral("Привет мир 2026") : QStringLiteral("Hello world 2026"));
            }
            r = recognize(img);
        }
        winrt::uninit_apartment();
    }).join();
    if (!r.engine)
        printf("текст с экрана: языка распознавания нет — проверка картинки пропущена\n");
    else
    {
        printf("ocr %s: %s\n", qPrintable(r.language), r.text.toUtf8().constData());
        check(r.text.contains(QStringLiteral("2026"))
                  && r.text.contains(r.language.startsWith(QLatin1String("ru")) ? QStringLiteral("мир") : QStringLiteral("world"), Qt::CaseInsensitive),
              "нарисованный текст распознаётся");
    }
    return bad;
}
}
