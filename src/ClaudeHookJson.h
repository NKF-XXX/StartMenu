#pragma once
#include <string>
#include <string_view>
#include <vector>

// Маленький разбор JSON с местами значений в исходном тексте. Нужен двоим: помощнику StartMenuHook.exe (без Qt)
// и правке settings.json, где чужие строки должны остаться байт в байт (QJson пересортировал бы ключи).
namespace HookJson
{
    struct Node
    {
        enum Type { Null, Bool, Number, String, Array, Object } type = Null;
        size_t from = 0, to = 0;        // место значения в тексте: [from, to)
        size_t keyFrom = 0;             // у члена объекта — начало ключа
        std::string key, str;           // раскодированные ключ и строка
        std::vector<Node> kids;
        const Node* find(std::string_view k) const
        {
            for (const Node& n : kids)
                if (type == Object && n.key == k)
                    return &n;
            return nullptr;
        }
        int count(std::string_view k) const
        {
            int c = 0;
            for (const Node& n : kids)
                c += type == Object && n.key == k;
            return c;
        }
        std::string_view text(std::string_view k) const // строковый член или пусто
        {
            const Node* n = find(k);
            return n && n->type == String ? std::string_view(n->str) : std::string_view();
        }
        size_t start() const { return key.empty() && !keyFrom ? from : keyFrom; }
    };

    class Parser
    {
    public:
        explicit Parser(std::string_view s) : m_s(s) {}
        bool parse(Node& out) // строгий JSON: комментарии и лишние запятые — ошибка
        {
            out = Node();
            m_p = m_s.substr(0, 3) == "\xEF\xBB\xBF" ? 3 : 0;
            ws();
            if (!value(out, 0))
                return false;
            ws();
            return m_p == m_s.size();
        }

    private:
        static constexpr int MaxDepth = 200;
        void ws()
        {
            while (m_p < m_s.size() && (m_s[m_p] == ' ' || m_s[m_p] == '\t' || m_s[m_p] == '\r' || m_s[m_p] == '\n'))
                ++m_p;
        }
        bool eat(char c)
        {
            if (m_p >= m_s.size() || m_s[m_p] != c)
                return false;
            ++m_p;
            return true;
        }
        bool word(std::string_view w)
        {
            if (m_s.substr(m_p, w.size()) != w)
                return false;
            m_p += w.size();
            return true;
        }
        bool hex4(unsigned& v)
        {
            if (m_p + 4 > m_s.size())
                return false;
            v = 0;
            for (int i = 0; i < 4; ++i)
            {
                const char c = m_s[m_p++];
                const int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
                if (d < 0)
                    return false;
                v = v * 16 + static_cast<unsigned>(d);
            }
            return true;
        }
        static void utf8(std::string& o, unsigned c)
        {
            if (c < 0x80)
                o += static_cast<char>(c);
            else if (c < 0x800)
            {
                o += static_cast<char>(0xC0 | (c >> 6));
                o += static_cast<char>(0x80 | (c & 63));
            }
            else if (c < 0x10000)
            {
                o += static_cast<char>(0xE0 | (c >> 12));
                o += static_cast<char>(0x80 | ((c >> 6) & 63));
                o += static_cast<char>(0x80 | (c & 63));
            }
            else
            {
                o += static_cast<char>(0xF0 | (c >> 18));
                o += static_cast<char>(0x80 | ((c >> 12) & 63));
                o += static_cast<char>(0x80 | ((c >> 6) & 63));
                o += static_cast<char>(0x80 | (c & 63));
            }
        }
        bool string(std::string& out)
        {
            if (!eat('"'))
                return false;
            while (m_p < m_s.size())
            {
                const char c = m_s[m_p++];
                if (c == '"')
                    return true;
                if (static_cast<unsigned char>(c) < 0x20)
                    return false;
                if (c != '\\')
                {
                    out += c;
                    continue;
                }
                if (m_p >= m_s.size())
                    return false;
                switch (m_s[m_p++])
                {
                case '"': out += '"'; break;
                case '\\': out += '\\'; break;
                case '/': out += '/'; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case 'n': out += '\n'; break;
                case 'r': out += '\r'; break;
                case 't': out += '\t'; break;
                case 'u':
                {
                    unsigned v = 0, lo = 0;
                    if (!hex4(v))
                        return false;
                    if (v >= 0xD800 && v < 0xDC00 && m_s.substr(m_p, 2) == "\\u")
                    {
                        const size_t back = m_p;
                        m_p += 2;
                        if (!hex4(lo))
                            return false;
                        if (lo >= 0xDC00 && lo < 0xE000)
                            v = 0x10000 + ((v - 0xD800) << 10) + (lo - 0xDC00);
                        else
                            m_p = back;
                    }
                    utf8(out, v >= 0xD800 && v < 0xE000 ? 0xFFFD : v);
                    break;
                }
                default: return false;
                }
            }
            return false;
        }
        bool number()
        {
            const auto digits = [this] {
                const size_t b = m_p;
                while (m_p < m_s.size() && m_s[m_p] >= '0' && m_s[m_p] <= '9')
                    ++m_p;
                return m_p > b;
            };
            eat('-');
            if (!eat('0') && !digits())
                return false;
            if (eat('.') && !digits())
                return false;
            if (eat('e') || eat('E'))
            {
                if (!eat('+'))
                    eat('-');
                return digits();
            }
            return true;
        }
        bool value(Node& n, int depth)
        {
            if (depth > MaxDepth || m_p >= m_s.size())
                return false;
            n.from = m_p;
            const char c = m_s[m_p];
            bool ok = false;
            if (c == '{' || c == '[')
            {
                const bool obj = c == '{';
                n.type = obj ? Node::Object : Node::Array;
                ++m_p;
                ws();
                ok = eat(obj ? '}' : ']');
                while (!ok)
                {
                    Node k;
                    ws();
                    if (obj)
                    {
                        k.keyFrom = m_p;
                        if (!string(k.key))
                            return false;
                        ws();
                        if (!eat(':'))
                            return false;
                        ws();
                    }
                    if (!value(k, depth + 1))
                        return false;
                    n.kids.push_back(std::move(k));
                    ws();
                    if (eat(obj ? '}' : ']'))
                        ok = true;
                    else if (!eat(','))
                        return false;
                }
            }
            else if (c == '"')
            {
                n.type = Node::String;
                ok = string(n.str);
            }
            else if (c == 't' || c == 'f')
            {
                n.type = Node::Bool;
                ok = word(c == 't' ? "true" : "false");
            }
            else if (c == 'n')
                ok = word("null");
            else
            {
                n.type = Node::Number;
                ok = number();
            }
            n.to = m_p;
            return ok;
        }
        std::string_view m_s;
        size_t m_p = 0;
    };

    inline std::string quote(std::string_view s)
    {
        std::string o = "\"";
        for (const char c : s)
        {
            if (c == '"' || c == '\\')
                (o += '\\') += c;
            else if (static_cast<unsigned char>(c) < 0x20)
            {
                constexpr char hex[] = "0123456789abcdef";
                (((o += "\\u00") += hex[(c >> 4) & 15])) += hex[c & 15];
            }
            else
                o += c;
        }
        return o += '"';
    }
}
