// ShowStructure.cpp

#include "ShowStructure.h"

namespace show
{
namespace
{
std::string keyOf(std::string_view label, std::string_view source)
{
    return label.empty() ? jsonKeyOf(source) : std::string(label);
}

std::string_view trimmed(std::string_view text)
{
    while (!text.empty() && text.front() == ' ') text.remove_prefix(1);
    while (!text.empty() && text.back() == ' ') text.remove_suffix(1);
    return text;
}
}

StructureRecorder::Scope StructureRecorder::section(std::string_view label, std::string_view title)
{
    if (!active()) return Scope();
    const std::string key = keyOf(label, title);
    if (key.empty()) return Scope();

    document->beginObject(key);
    return Scope(document);
}

void StructureRecorder::entry(std::string_view label, std::string_view key, std::string_view value)
{
    if (!active()) return;
    if (const std::string name = keyOf(label, key); !name.empty()) document->field(name, value);
}

void StructureRecorder::line(std::string_view text)
{
    if (!active()) return;
    if (const std::string_view line = trimmed(text); !line.empty()) document->line(line);
}

StructureRecorder::Scope StructureRecorder::table(std::string_view label)
{
    columns.clear();
    if (!active()) return Scope();

    document->beginArray(label.empty() ? "table" : label);
    return Scope(document);
}

void StructureRecorder::column(std::string_view label, std::string_view title, bool visible)
{
    if (active()) columns.push_back({ keyOf(label, title), visible });
}

StructureRecorder::Scope StructureRecorder::row()
{
    nextCell = 0;
    if (!active()) return Scope();

    document->beginObject({});
    return Scope(document);
}

void StructureRecorder::cell(std::string_view text)
{
    if (active() && nextCell < columns.size() && columns[nextCell].visible && !columns[nextCell].key.empty())
        document->field(columns[nextCell].key, text);
    ++nextCell;
}

void StructureRecorder::omittedCell()
{
    ++nextCell;
}

StructureRecorder::Scope StructureRecorder::array(std::string_view label)
{
    if (!active()) return Scope();

    document->beginArray(label.empty() ? "items" : label);
    return Scope(document);
}

StructureRecorder::Scope StructureRecorder::item()
{
    if (!active()) return Scope();

    document->beginObject({});
    return Scope(document);
}

void StructureRecorder::element(std::string_view text)
{
    if (active()) document->element(text);
}
}
