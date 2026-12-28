#include "WhatsNew.h"
#include "Lang.h"
#include "Shell.h"
#include "Skin.h"
#include "Theme.h"

#include <QDesktopServices>
#include <QFontMetrics>
#include <QLocale>
#include <QMouseEvent>
#include <QPainter>
#include <QRegularExpression>
#include <QUrl>
#include <QWheelEvent>

namespace
{
constexpr int kWidth = 420;
constexpr int kPad = 20;
constexpr int kGap = 10;
constexpr int kRow = 32;

QFont bodyFont()
{
    QFont f = Skin::current().font(Skin::Font::ListRow);
    f.setPixelSize(13);
    return f;
}

QFont leadFont()
{
    QFont f = bodyFont();
    f.setWeight(QFont::DemiBold);
    return f;
}

QFont smallFont()
{
    QFont f = bodyFont();
    f.setPixelSize(12);
    return f;
}

QString longDate(const QDate& d)
{
    const QString lang = Lang::current();
    const char* f = "d MMMM yyyy";
    if (lang == QLatin1String("en"))
        f = "MMMM d, yyyy";
    else if (lang == QLatin1String("de"))
        f = "d. MMMM yyyy";
    else if (lang == QLatin1String("es") || lang == QLatin1String("pt"))
        f = "d 'de' MMMM 'de' yyyy";
    else if (lang == QLatin1String("ja") || lang == QLatin1String("zh"))
        f = "yyyy年M月d日";
    return Lang::locale().toString(d, QString::fromUtf8(f));
}

QString clean(QString s)
{
    static const QRegularExpression link(QStringLiteral("!?\\[([^\\]]*)\\]\\([^)]*\\)")), tag(QStringLiteral("<[^>]*>")), edge(QStringLiteral("^[^\\p{L}\\p{N}«“\"(]+"));
    s.replace(link, QStringLiteral("\\1")).remove(tag).remove(QStringLiteral("**")).remove(QLatin1Char('`'));
    return s.remove(edge).trimmed(); // смайлик и пробелы перед названием раздела
}
}

namespace WhatsNew
{
QStringList bulletsFor(const QString& version)
{
    // Коротко: что человек заметит. Каждая версия — свой список; для остальных карточка не показывается.
    if (version == QLatin1String("1.0.8"))
        return {TXT("Меню кнопки питания: блокировка, выход, сон, гибернация, перезагрузка и выключение"),
                TXT("Лишние пункты можно скрыть: «Настройки» → «Поведение» → «Меню кнопки питания»"),
                TXT("Обновления проверяются по контрольной сумме перед установкой"),
                TXT("Плитки и настройки больше не теряются, если файл на миг занят другой программой")};
    if (version == QLatin1String("1.0.5"))
        return {TXT("Выбор вместо галочек: переключатели «Вкл | Выкл» в настройках и мастере"),
                TXT("Ширина и выравнивание ярлыков без группы — мышью: тяните по пустому месту блока"),
                TXT("Номер версии всегда кликабелен: проверка, скрыть уведомление, автообновление"),
                TXT("В мастере первого запуска — плитки с подписями или без")};
    if (version == QLatin1String("1.0.4"))
        return {TXT("Ярлыки без группы выравниваются по плиткам соседних групп: ПКМ по ним → «Выравнивание»"),
                TXT("Папки и ссылки можно добавлять без группы: ПКМ по пустому месту → «Добавить ярлык»"),
                TXT("Плеер: запоздавшая обложка Spotify теперь появляется, а без обложки виден значок приложения"),
                TXT("Установщик с нашей иконкой, проверка обновлений каждые 30 минут")};
    return {};
}

QList<Note> plain(const QStringList& bullets)
{
    QList<Note> out;
    for (const QString& b : bullets)
        out.append({{}, b, false});
    return out;
}

QList<Note> parse(const QString& markdown, bool russian)
{
    QString md = markdown;
    md.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    // Русский текст — в своём <details> с «По-русски», он последний и может содержать такие же свёртки внутри
    static const QRegularExpression russianAt(QStringLiteral("<details[^>]*>\\s*<summary>(?:(?!</summary>).)*рус(?:(?!</summary>).)*</summary>"),
                                              QRegularExpression::DotMatchesEverythingOption | QRegularExpression::CaseInsensitiveOption);
    if (const auto m = russianAt.match(md); m.hasMatch())
        md = russian && !md.mid(m.capturedEnd()).trimmed().isEmpty() ? md.mid(m.capturedEnd()) : md.left(m.capturedStart());
    // Прочие свёртки: заголовок — пункт, содержимое (таблицы и картинки) остаётся на странице выпуска
    static const QRegularExpression fold(QStringLiteral("<details[^>]*>\\s*<summary>(.*?)</summary>.*?</details>"), QRegularExpression::DotMatchesEverythingOption);
    md.replace(fold, QStringLiteral("\n- \\1\n"));
    // Ссылки и картинки в карточке не нажимаются: от ссылки остаётся её текст
    static const QRegularExpression picture(QStringLiteral("!\\[[^\\]]*\\]\\([^)]*\\)")), link(QStringLiteral("\\[([^\\]]+)\\]\\([^)]*\\)"));
    md.remove(picture).replace(link, QStringLiteral("\\1"));
    md.replace(QStringLiteral("<b>"), QStringLiteral("**")).replace(QStringLiteral("</b>"), QStringLiteral("**"));

    QList<Note> out;
    QStringList free; // обычный текст — на случай, если списка в описании нет
    static const QRegularExpression bullet(QStringLiteral("^\\s*[-*+]\\s+(.*)$")), lead(QStringLiteral("^\\*\\*(.+?)\\*\\*\\s*(.*)$")),
        section(QStringLiteral("^(?:##+\\s+(.*)|\\*\\*([^*]+)\\*\\*)$"));
    for (const QString& raw : md.split(QLatin1Char('\n')))
    {
        const QString line = raw.trimmed();
        if (line.isEmpty())
            continue;
        if (const auto b = bullet.match(raw); b.hasMatch())
        {
            const auto l = lead.match(b.captured(1).trimmed());
            // Выделенное — отдельная мысль, только если оно закончено знаком; иначе фразу не рвём
            const bool whole = l.hasMatch() && (l.captured(2).isEmpty() || QStringLiteral(".:!?…").contains(clean(l.captured(1)).right(1)));
            const Note n = whole ? Note{clean(l.captured(1)), l.captured(2).remove(QStringLiteral("**")).remove(QLatin1Char('`')).trimmed(), false} : Note{{}, clean(b.captured(1)), false};
            if (!n.lead.isEmpty() || !n.text.isEmpty())
                out.append(n);
        }
        else if (const auto h = section.match(line); h.hasMatch())
        {
            if (const QString t = clean(h.captured(1) + h.captured(2)); !t.isEmpty())
                out.append({t, {}, true});
        }
        else if (raw.startsWith(QLatin1String("  ")) && !out.isEmpty() && !out.last().heading) // продолжение пункта
            out.last().text += QLatin1Char(' ') + clean(line);
        else if (!line.startsWith(QLatin1Char('#')) && !clean(line).isEmpty())
            free << clean(line);
    }
    for (int i = int(out.size()) - 1; i >= 0; --i) // раздел без пунктов — лишний
        if (out[i].heading && (i + 1 == out.size() || out[i + 1].heading))
            out.removeAt(i);
    return out.isEmpty() ? plain(free) : out;
}
}

WhatsNewCard::WhatsNewCard(QWidget* parent)
    : QWidget(parent, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowDoesNotAcceptFocus | Qt::NoDropShadowWindowHint)
{
    // Отдельное окно: не режется краями меню, не берёт фокус (меню не закрывается), стекло под карточкой
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_ShowWithoutActivating);
    setMouseTracking(true);
    hide();
}

void WhatsNewCard::setContent(const QString& version, const QDate& date, const QList<WhatsNew::Note>& notes)
{
    m_offer = m_loading = false;
    m_version = version;
    m_date = date;
    m_notes = notes;
    m_scroll = 0;
    relayout();
}

void WhatsNewCard::setOffer(const QString& version, const QDate& date, const QString& current, const QList<WhatsNew::Note>& notes, bool loading)
{
    m_offer = true;
    m_loading = loading;
    m_version = version;
    m_current = current;
    m_date = date;
    m_notes = notes;
    m_scroll = 0;
    relayout();
}

QString WhatsNewCard::subtitle() const
{
    QStringList out;
    if (m_date.isValid())
        out << TXT("Вышла %1").arg(longDate(m_date));
    if (m_offer)
        out << TXT("у вас %1").arg(m_current);
    return out.join(QStringLiteral(" · "));
}

int WhatsNewCard::layoutNotes(QPainter* p, int top) const
{
    const int w = kWidth - 2 * kPad;
    int y = top;
    const auto block = [&](const QFont& f, const QColor& c, const QString& text, int x, int width) {
        const QRect r = QFontMetrics(f).boundingRect(QRect(0, 0, width, 10000), Qt::TextWordWrap, text);
        if (p)
        {
            p->setFont(f);
            p->setPen(c);
            p->drawText(QRect(x, y, width, r.height()), Qt::TextWordWrap, text);
        }
        y += r.height();
    };
    const QColor text = Theme::TextColor.color(), sub = Theme::SubText.color();
    if (m_notes.isEmpty())
        block(bodyFont(), sub, m_loading ? TXT("Загружаю список изменений…") : TXT("Список изменений — на странице выпуска."), kPad, w);
    for (int i = 0; i < m_notes.size(); ++i)
    {
        const WhatsNew::Note& n = m_notes[i];
        if (n.heading)
        {
            y += i ? 6 : 0;
            block(smallFont(), sub, n.lead, kPad, w);
            y += 6;
            continue;
        }
        if (p)
        {
            p->setPen(Qt::NoPen);
            p->setBrush(sub);
            p->drawEllipse(QPointF(kPad + 3, y + QFontMetrics(bodyFont()).height() / 2.0), 2, 2);
        }
        if (!n.lead.isEmpty())
            block(leadFont(), text, n.lead, kPad + 16, w - 22);
        if (!n.text.isEmpty())
            block(bodyFont(), n.lead.isEmpty() ? text : sub, n.text, kPad + 16, w - 22);
        y += kGap;
    }
    return y - top;
}

// Высота — по тексту, но не выше отведённого места: дальше список прокручивается колесом
void WhatsNewCard::relayout()
{
    const QFontMetrics fm(bodyFont());
    int h = kPad + QFontMetrics(Skin::current().font(Skin::Font::GroupTitle)).height();
    if (!subtitle().isEmpty())
        h += 4 + QFontMetrics(smallFont()).height();
    h += 14;
    const int foot = 12 + (m_offer ? 0 : 24 + 8) + kRow + kPad;
    m_listH = layoutNotes(nullptr, 0);
    m_list = QRect(0, h, kWidth, qMin(m_listH, qMax(80, m_maxH - h - foot)));
    m_scroll = qBound(0, m_scroll, m_listH - m_list.height());
    h += m_list.height() + 12;
    m_check = m_later = {};
    if (!m_offer)
    {
        m_check = QRect(kPad, h, fm.horizontalAdvance(TXT("Больше не показывать «Что нового»")) + 26, 24);
        h += 24 + 8;
    }
    const int btnW = QFontMetrics(leadFont()).horizontalAdvance(m_offer ? TXT("Обновить") : TXT("Понятно")) + 36;
    m_button = QRect(kWidth - kPad - btnW, h, btnW, kRow);
    if (m_offer)
    {
        const int w = fm.horizontalAdvance(TXT("Позже")) + 28;
        m_later = QRect(m_button.left() - 8 - w, h, w, kRow);
    }
    m_link = QRect(kPad, h, fm.horizontalAdvance(TXT("Все изменения")), kRow);
    m_close = QRect(kWidth - 34, 12, 22, 22);
    resize(kWidth, h + kRow + kPad);
    update();
}

void WhatsNewCard::showCard()
{
    m_pane.grab(geometry());
    show();
    raise();
}

void WhatsNewCard::showEvent(QShowEvent*) { MenuPane::blur(this); }
void WhatsNewCard::resizeEvent(QResizeEvent*)
{
    if (isVisible())
        MenuPane::blur(this);
}

void WhatsNewCard::placeIn(const QRect& area)
{
    if (const int max = qMax(260, area.height() - 32); max != m_maxH)
    {
        m_maxH = max;
        relayout();
    }
    move(area.right() - width() - 16, area.bottom() - height() - 16);
}

void WhatsNewCard::paintEvent(QPaintEvent*)
{
    const MenuPane::BrightText bright(true);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    m_pane.paint(p, rect(), geometry());

    const QColor text = Theme::TextColor.color(), sub = Theme::SubText.color();
    const QFont titleF = Skin::current().font(Skin::Font::GroupTitle);
    const QFontMetrics tfm(titleF);
    p.setPen(text);
    p.setFont(titleF);
    p.drawText(QRect(kPad, kPad, kWidth - 2 * kPad - 24, tfm.height()), Qt::AlignLeft | Qt::AlignVCenter,
               (m_offer ? TXT("Доступна версия %1") : TXT("Что нового в версии %1")).arg(m_version));
    p.setFont(smallFont());
    p.setPen(sub);
    p.drawText(QRect(kPad, kPad + tfm.height() + 4, kWidth - 2 * kPad, QFontMetrics(smallFont()).height()), Qt::AlignLeft | Qt::AlignVCenter, subtitle());
    {
        const QPointF c = QRectF(m_close).center();
        p.setPen(QPen(m_hover == Close ? text : sub, 1.5, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(c.x() - 4, c.y() - 4), QPointF(c.x() + 4, c.y() + 4));
        p.drawLine(QPointF(c.x() + 4, c.y() - 4), QPointF(c.x() - 4, c.y() + 4));
    }

    p.save();
    p.setClipRect(m_list);
    layoutNotes(&p, m_list.top() - m_scroll);
    p.restore();
    if (m_listH > m_list.height())
    {
        const qreal k = qreal(m_list.height()) / m_listH, len = qMax(24.0, m_list.height() * k);
        const qreal y = m_list.top() + (m_list.height() - len) * m_scroll / (m_listH - m_list.height());
        QColor bar = text;
        bar.setAlpha(70);
        p.setPen(Qt::NoPen);
        p.setBrush(bar);
        p.drawRoundedRect(QRectF(kWidth - 9, y, 3, len), 1.5, 1.5);
    }

    if (!m_check.isNull())
    {
        const QRectF box(m_check.left(), m_check.center().y() - 8, 16, 16);
        p.setPen(QPen(m_hover == Check ? text : sub, 1.3));
        p.setBrush(m_dontShow ? Theme::Accent.color() : QBrush(Qt::NoBrush));
        p.drawRoundedRect(box, 4, 4);
        if (m_dontShow)
        {
            p.setPen(QPen(QColor(Qt::white), 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.setBrush(Qt::NoBrush);
            const QPointF pts[3] = {{box.left() + 3.5, box.center().y()}, {box.left() + 6.8, box.bottom() - 4.2}, {box.right() - 3.2, box.top() + 4.4}};
            p.drawPolyline(pts, 3);
        }
        p.setFont(bodyFont());
        p.setPen(sub);
        p.drawText(m_check.adjusted(24, 0, 0, 0), Qt::AlignLeft | Qt::AlignVCenter, TXT("Больше не показывать «Что нового»"));
    }

    QFont linkF = bodyFont();
    linkF.setUnderline(m_hover == Link);
    p.setFont(linkF);
    p.setPen(m_hover == Link ? text : sub);
    p.drawText(m_link, Qt::AlignLeft | Qt::AlignVCenter, TXT("Все изменения"));
    if (!m_later.isNull())
    {
        QColor soft = text;
        soft.setAlpha(m_hover == Later ? 40 : 22);
        p.setPen(Qt::NoPen);
        p.setBrush(soft);
        p.drawRoundedRect(QRectF(m_later), 8, 8);
        p.setFont(bodyFont());
        p.setPen(text);
        p.drawText(m_later, Qt::AlignCenter, TXT("Позже"));
    }
    const QColor a = Theme::Accent.color();
    p.setPen(Qt::NoPen);
    p.setBrush(m_hover == Button ? a.lighter(112) : a);
    p.drawRoundedRect(QRectF(m_button), 8, 8);
    // Подпись на акценте — белая или тёмная, что контрастнее
    const bool darkText = (0.2126 * a.redF() + 0.7152 * a.greenF() + 0.0722 * a.blueF()) > 0.62;
    p.setFont(leadFont());
    p.setPen(darkText ? QColor(0x10, 0x12, 0x18) : QColor(Qt::white));
    p.drawText(m_button, Qt::AlignCenter, m_offer ? TXT("Обновить") : TXT("Понятно"));
}

int WhatsNewCard::hotAt(const QPoint& pos) const
{
    return m_button.contains(pos) ? Button : m_link.contains(pos) ? Link : m_close.contains(pos) ? Close : m_check.contains(pos) ? Check : m_later.contains(pos) ? Later : None;
}

void WhatsNewCard::mouseMoveEvent(QMouseEvent* e)
{
    if (const int h = hotAt(e->position().toPoint()); h != m_hover)
    {
        m_hover = h;
        setCursor(h ? Qt::PointingHandCursor : Qt::ArrowCursor);
        update();
    }
}

void WhatsNewCard::leaveEvent(QEvent*)
{
    m_hover = None;
    update();
}

void WhatsNewCard::wheelEvent(QWheelEvent* e)
{
    const int was = m_scroll;
    m_scroll = qBound(0, m_scroll - e->angleDelta().y() / 2, m_listH - m_list.height());
    if (m_scroll != was)
        update();
    e->accept();
}

void WhatsNewCard::mousePressEvent(QMouseEvent* e)
{
    if (e->button() != Qt::LeftButton)
        return;
    switch (hotAt(e->position().toPoint()))
    {
    case Link:
        QDesktopServices::openUrl(QUrl(QStringLiteral("https://github.com/NKF-XXX/StartMenu/releases/tag/v%1").arg(m_version)));
        break;
    case Check:
        m_dontShow = !m_dontShow;
        update();
        break;
    case Button:
        hide();
        if (m_offer)
            emit updateRequested();
        else
            emit dismissed(m_dontShow);
        break;
    case Close:
    case Later:
        hide();
        if (!m_offer)
            emit dismissed(m_dontShow);
        break;
    default:
        break;
    }
}

void runWhatsNewSelfTest(const std::function<void(bool, const char*)>& check)
{
    const QString md = QString::fromUtf8("# StartMenu 9.0\r\n\r\nIntro text.\r\n\r\n## \xF0\x9F\x8E\xAE Games\r\n\r\n- **No popups.** The `menu` stays [closed](https://x.y).\r\n- Plain item\r\n\r\n## Empty\r\n\r\n"
                                         "<details>\r\n<summary><b>По-русски</b></summary>\r\n\r\nВступление.\r\n\r\n**Игры**\r\n- **Не выскакивает.** Меню закрыто.\r\n\r\n</details>\r\n");
    const QList<WhatsNew::Note> en = WhatsNew::parse(md, false), ru = WhatsNew::parse(md, true);
    check(en.size() == 3 && en[0].heading && en[0].lead == QLatin1String("Games") && en[1].lead == QLatin1String("No popups.") && en[2].text == QLatin1String("Plain item"),
          "обновление: разделы и пункты из описания выпуска");
    check(ru.size() == 2 && ru[0].heading && ru[0].lead == QStringLiteral("Игры") && ru[1].text == QStringLiteral("Меню закрыто."), "обновление: русский раздел — для русского языка");
    check(WhatsNew::parse(QStringLiteral("- **Smooth drawing** after sync."), false).value(0).text == QLatin1String("Smooth drawing after sync."), "обновление: выделенный кусок фразы не отрывается");
    check(WhatsNew::parse(QStringLiteral("Just a fix."), true).value(0).text == QLatin1String("Just a fix.") && WhatsNew::parse({}, true).isEmpty(), "обновление: описание без списка и пустое");
    check(WhatsNew::parse(QStringLiteral("- See [the page](https://a.b/c?d=1) now"), false).value(0).text == QLatin1String("See the page now"), "обновление: от ссылки остаётся текст");
    const QString folds = QString::fromUtf8("# V\n## New\n<details>\n<summary><b>Taskbar.</b> Islands</summary>\n<br>\n| a | b |\n- inner\n</details>\n## Before\n- One\n"
                                            "<details>\n<summary><b>По-русски</b></summary>\n### Новое\n<details>\n<summary><b>Панель.</b> Островки</summary>\n- внутри\n</details>\n### Прежде\n- Раз\n</details>\n");
    const QList<WhatsNew::Note> fe = WhatsNew::parse(folds, false), fr = WhatsNew::parse(folds, true);
    check(fe.size() == 4 && fe[1].lead == QLatin1String("Taskbar.") && fe[1].text == QLatin1String("Islands") && fe[3].text == QLatin1String("One"), "обновление: свёртки описания — пункты без содержимого");
    check(fr.size() == 4 && fr[0].lead == QStringLiteral("Новое") && fr[1].lead == QStringLiteral("Панель.") && fr[3].text == QStringLiteral("Раз"), "обновление: свёртки внутри русского раздела");
    WhatsNewCard card(nullptr);
    QList<WhatsNew::Note> many;
    for (int i = 0; i < 60; ++i)
        many.append({QStringLiteral("Пункт"), QStringLiteral("Описание"), false});
    card.setOffer(QStringLiteral("9.0"), QDate(2026, 12, 28), QStringLiteral("2.0.0"), many, false);
    card.placeIn(QRect(0, 0, 900, 600));
    check(card.height() <= 600 - 32 && card.geometry().bottom() < 600, "обновление: длинный список не выше меню");
}
