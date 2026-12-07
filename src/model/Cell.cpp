#include "model/Cell.h"

#include <cmath>
#include <utility>

using namespace Qt::StringLiterals;

namespace hump {

Value Value::numeric(double number)
{
    return std::isfinite(number) ? Value{Number, number, {}} : error(u"#NUM!"_s);
}

Value Value::string(QString text)
{
    return {Text, 0, std::move(text)};
}

Value Value::boolean(bool value)
{
    return {Boolean, value ? 1.0 : 0.0, {}};
}

Value Value::error(QString code)
{
    return {Error, 0, std::move(code)};
}

QString Value::display() const
{
    switch (type) {
    case Number: return QString::number(number, 'g', 15);
    case Boolean: return number ? u"TRUE"_s : u"FALSE"_s;
    case Text:
    case Error: return text;
    case Blank: return {};
    }
    return {};
}

QString Cell::entry() const
{
    return formula.isEmpty() ? value.display() : u'=' + formula;
}

bool Cell::hasContent() const
{
    return value.type != Value::Blank || !formula.isEmpty();
}

}
