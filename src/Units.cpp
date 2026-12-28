#include "Units.h"
#include "Lang.h"

#include <QLocale>
#include <QRegularExpression>
#include <cmath>

namespace
{
    enum class Kind { Length, Mass, Volume, Area, Speed, Data, Temp, Angle };

    struct Unit
    {
        Kind kind;
        double k;             // во сколько раз больше основной единицы; у температуры не используется
        const char* lat;      // подпись, если спросили латиницей
        const char* cyr;      // и по-русски
        const char* words;    // как пишут, через пробел
        const char* into;     // во что переводить, если не сказано
    };

    // Основные: метр, грамм, литр, квадратный метр, км/ч, байт, градус Цельсия, градус угла.
    // Одиночные «m», «g», «c» и подобные понимаем только вместе с «в …»: иначе это обычный поиск.
    const Unit kUnits[] = {
        {Kind::Length, 0.001, "mm", "мм", "mm мм миллиметр миллиметра миллиметров миллиметры миллиметрах millimeter millimeters", "in"},
        {Kind::Length, 0.01, "cm", "см", "cm см сантиметр сантиметра сантиметров сантиметры сантиметрах centimeter centimeters", "in"},
        {Kind::Length, 1, "m", "м", "m м метр метра метров метры метрах meter meters metre metres", "ft"},
        {Kind::Length, 1000, "km", "км", "km км километр километра километров километры километрах kilometer kilometers", "mi"},
        {Kind::Length, 0.0254, "in", "дюйм.", "in inch inches \" дюйм дюйма дюймов дюймы дюймах", "cm"},
        {Kind::Length, 0.3048, "ft", "фут.", "ft foot feet фут фута футов футы футах", "m"},
        {Kind::Length, 0.9144, "yd", "ярд.", "yd yard yards ярд ярда ярдов ярды ярдах", "m"},
        {Kind::Length, 1609.344, "mi", "миль", "mi mile miles миля мили миль милях", "km"},
        {Kind::Mass, 0.001, "mg", "мг", "mg мг миллиграмм миллиграмма миллиграммов миллиграммах", "g"},
        {Kind::Mass, 1, "g", "г", "g г гр грамм грамма граммов граммы граммах gram grams", "oz"},
        {Kind::Mass, 1000, "kg", "кг", "kg кг килограмм килограмма килограммов килограммы килограммах kilogram kilograms", "lb"},
        {Kind::Mass, 1e6, "t", "т", "t т тонна тонны тонн тоннах ton tons", "kg"},
        {Kind::Mass, 28.349523125, "oz", "унц.", "oz ounce ounces унция унции унций унциях", "g"},
        {Kind::Mass, 453.59237, "lb", "фунт.", "lb lbs pound pounds фунт фунта фунтов фунты фунтах", "kg"},
        {Kind::Volume, 0.001, "ml", "мл", "ml мл миллилитр миллилитра миллилитров миллилитрах", "floz"},
        {Kind::Volume, 1, "l", "л", "l л литр литра литров литры литрах liter liters litre litres", "gal"},
        {Kind::Volume, 0.0295735295625, "fl oz", "жидк. унц.", "floz", "ml"},
        {Kind::Volume, 3.785411784, "gal", "галл.", "gal gallon gallons галлон галлона галлонов галлоны галлонах", "l"},
        {Kind::Area, 1, "m²", "м²", "m2 m² м2 м²", "ft2"},
        {Kind::Area, 0.09290304, "ft²", "кв. фут.", "ft2 ft² sqft", "m2"},
        {Kind::Area, 1e4, "ha", "га", "ha га гектар гектара гектаров гектарах", "m2"},
        {Kind::Area, 4046.8564224, "ac", "акр.", "acre acres акр акра акров акрах", "ha"},
        {Kind::Speed, 1, "km/h", "км/ч", "km/h kmh kph км/ч", "mph"},
        {Kind::Speed, 1.609344, "mph", "миль/ч", "mph миль/ч", "km/h"},
        {Kind::Speed, 3.6, "m/s", "м/с", "m/s м/с", "km/h"},
        {Kind::Data, 1, "B", "Б", "byte bytes байт байта байтах", "kb"},
        {Kind::Data, 1024, "KB", "КБ", "kb кб килобайт килобайта килобайтах", "mb"},
        {Kind::Data, 1048576, "MB", "МБ", "mb мб мегабайт мегабайта мегабайтах", "gb"},
        {Kind::Data, 1073741824, "GB", "ГБ", "gb гб гигабайт гигабайта гигабайтах", "mb"},
        {Kind::Data, 1099511627776, "TB", "ТБ", "tb тб терабайт терабайта терабайтах", "gb"},
        {Kind::Temp, 0, "°C", "°C", "c °c с °с celsius цельсий цельсия цельсию градус градуса градусов", "f"},
        {Kind::Temp, 1, "°F", "°F", "f °f ф °ф fahrenheit фаренгейт фаренгейта фаренгейту", "c"},
        {Kind::Temp, 2, "K", "K", "k kelvin кельвин кельвина кельвинов кельвинах", "c"},
        {Kind::Angle, 1, "°", "°", "deg degree degrees", "rad"},
        {Kind::Angle, 57.29577951308232, "rad", "рад", "rad radian radians рад радиан радиана радианах", "deg"},
    };

    const Unit* unitOf(const QString& word)
    {
        for (const Unit& u : kUnits)
            if (QString::fromUtf8(u.words).split(QLatin1Char(' ')).contains(word))
                return &u;
        return nullptr;
    }

    double toCelsius(double v, double k) { return k == 1 ? (v - 32) * 5 / 9 : k == 2 ? v - 273.15 : v; }
    double fromCelsius(double v, double k) { return k == 1 ? v * 9 / 5 + 32 : k == 2 ? v + 273.15 : v; }

    QString number(double v)
    {
        QLocale loc = Lang::locale();
        loc.setNumberOptions(QLocale::OmitGroupSeparator);
        const double a = std::abs(v);
        const int decimals = a >= 1000 ? 1 : a >= 1 ? 3 : 6;
        const double p = std::pow(10.0, decimals);
        const double r = std::round(v * p) / p;
        return r == 0 && v != 0 ? loc.toString(v, 'g', 4) : loc.toString(r, 'g', 15);
    }
}

namespace Units
{
bool convert(const QString& query, Result& out)
{
    // Число, единица и, если есть, «в / to / = единица»
    static const QRegularExpression re(QStringLiteral(
        "^\\s*(-?\\d+(?:[.,]\\d+)?)\\s*([^\\s\\d=>-][^\\s=>-]*)(?:\\s*(?:=|->|→|\\sв\\s|\\sto\\s|\\sin\\s)\\s*([^\\s=]+))?\\s*\\??\\s*$"));
    const auto m = re.match(query.toLower());
    if (!m.hasMatch())
        return false;
    const QString fromWord = m.captured(2), toWord = m.captured(3);
    const Unit* from = unitOf(fromWord);
    if (!from || (toWord.isEmpty() && fromWord.size() == 1 && fromWord != QLatin1String("\"") && from->kind != Kind::Temp))
        return false;
    const Unit* to = unitOf(toWord.isEmpty() ? QString::fromLatin1(from->into) : toWord);
    if (!to || to->kind != from->kind || to == from)
        return false;
    bool ok = false;
    const double v = m.captured(1).replace(QLatin1Char(','), QLatin1Char('.')).toDouble(&ok);
    if (!ok || (from->kind != Kind::Temp && v < 0))
        return false;
    const double r = from->kind == Kind::Temp ? fromCelsius(toCelsius(v, from->k), to->k) : v * from->k / to->k;
    if (!std::isfinite(r))
        return false;
    bool cyr = false;
    for (const QChar c : query)
        cyr |= c.script() == QChar::Script_Cyrillic;
    cyr |= Lang::locale().language() == QLocale::Russian;
    const auto sign = [cyr](const Unit* u) { return QString::fromUtf8(cyr ? u->cyr : u->lat); };
    const auto with = [&](double n, const Unit* u) { return number(n) + (u->kind == Kind::Angle && u->k == 1 ? QString() : QStringLiteral(" ")) + sign(u); };
    out.text = with(r, to);
    out.line = with(v, from) + QStringLiteral(" = ") + out.text;
    return true;
}

QStringList selfTest()
{
    QStringList bad;
    const auto is = [&](const char* q, double want) {
        Result r;
        const bool ok = convert(QString::fromUtf8(q), r);
        const double got = Lang::locale().toDouble(r.text.section(QLatin1Char(' '), 0, 0));
        if (!ok || std::abs(got - want) > 0.001 * std::max(1.0, std::abs(want)))
            bad << QStringLiteral("единицы: «%1» → «%2»").arg(QString::fromUtf8(q), r.text);
    };
    const auto no = [&](const char* q) {
        Result r;
        if (convert(QString::fromUtf8(q), r))
            bad << QStringLiteral("единицы: «%1» — не перевод, а вышло «%2»").arg(QString::fromUtf8(q), r.text);
    };
    is("10 in", 25.4);
    is("10in", 25.4);
    is("10 дюймов", 25.4);
    is("27\"", 68.58);
    is("5 км в мили", 3.107);
    is("5 km to mi", 3.107);
    is("10 cm in in", 3.937);
    is("10 м в футах", 32.808);
    is("1,5 гб в мб", 1536);
    is("100 f", 37.778);
    is("-40 c", -40);
    is("0 c in k", 273.15);
    is("180 фунтов", 81.647);
    is("60 mph", 96.561);
    for (const char* q : {"10", "in", "10 м", "3 t", "2026 report", "10 in to kg", "5 km to km", "7 zip", "-5 kg", "10 cm to"})
        no(q);
    return bad;
}
}
