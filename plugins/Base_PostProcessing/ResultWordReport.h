#pragma once

#include <QDataStream>
#include <QStringList>
#include <QXmlStreamWriter>

namespace ResultWordReport
{
inline bool write(QIODevice& output, const QString& title, const QList<QStringList>& rows)
{
    if (rows.isEmpty() || rows.first().isEmpty()) return false;
    QByteArray document;
    QXmlStreamWriter xml(&document);
    xml.writeStartDocument();
    xml.writeStartElement(QStringLiteral("w:document"));
    xml.writeNamespace(QStringLiteral("http://schemas.openxmlformats.org/wordprocessingml/2006/main"),
                       QStringLiteral("w"));
    xml.writeStartElement(QStringLiteral("w:body"));
    auto paragraph = [&](const QString& text, bool bold) {
        xml.writeStartElement(QStringLiteral("w:p"));
        xml.writeStartElement(QStringLiteral("w:r"));
        if (bold) {
            xml.writeStartElement(QStringLiteral("w:rPr"));
            xml.writeEmptyElement(QStringLiteral("w:b"));
            xml.writeEndElement();
        }
        xml.writeTextElement(QStringLiteral("w:t"), text);
        xml.writeEndElement();
        xml.writeEndElement();
    };
    paragraph(title, true);
    xml.writeStartElement(QStringLiteral("w:tbl"));
    xml.writeStartElement(QStringLiteral("w:tblPr"));
    xml.writeEmptyElement(QStringLiteral("w:tblW"));
    xml.writeAttribute(QStringLiteral("w:w"), QStringLiteral("5000"));
    xml.writeAttribute(QStringLiteral("w:type"), QStringLiteral("pct"));
    xml.writeStartElement(QStringLiteral("w:tblBorders"));
    for (const auto& edge : {"top", "left", "bottom", "right", "insideH", "insideV"}) {
        xml.writeEmptyElement(QStringLiteral("w:") + QLatin1String(edge));
        xml.writeAttribute(QStringLiteral("w:val"), QStringLiteral("single"));
        xml.writeAttribute(QStringLiteral("w:sz"), QStringLiteral("4"));
        xml.writeAttribute(QStringLiteral("w:color"), QStringLiteral("CBD5E1"));
    }
    xml.writeEndElement();
    xml.writeEndElement();
    xml.writeStartElement(QStringLiteral("w:tblGrid"));
    for (qsizetype column = 0; column < rows.first().size(); ++column) {
        xml.writeEmptyElement(QStringLiteral("w:gridCol"));
        xml.writeAttribute(QStringLiteral("w:w"), QString::number(column == 0 ? 2700 : 11500 / qMax(qsizetype(1), rows.first().size() - 1)));
    }
    xml.writeEndElement();
    for (qsizetype row = 0; row < rows.size(); ++row) {
        xml.writeStartElement(QStringLiteral("w:tr"));
        if (row == 0) {
            xml.writeStartElement(QStringLiteral("w:trPr"));
            xml.writeEmptyElement(QStringLiteral("w:tblHeader"));
            xml.writeEndElement();
        }
        for (const auto& cell : rows[row]) {
            xml.writeStartElement(QStringLiteral("w:tc"));
            paragraph(cell, row == 0);
            xml.writeEndElement();
        }
        xml.writeEndElement();
    }
    xml.writeEndElement();
    xml.writeStartElement(QStringLiteral("w:sectPr"));
    xml.writeEmptyElement(QStringLiteral("w:pgSz"));
    xml.writeAttribute(QStringLiteral("w:w"), QStringLiteral("16838"));
    xml.writeAttribute(QStringLiteral("w:h"), QStringLiteral("11906"));
    xml.writeAttribute(QStringLiteral("w:orient"), QStringLiteral("landscape"));
    xml.writeEndDocument();
    if (xml.hasError()) return false;

    // The report has three small parts. ZIP's stored method keeps the package
    // self-contained without an external archiver or a compression library.
    struct Part { QByteArray name, bytes; quint32 crc = 0, offset = 0; };
    Part parts[]{
        {"[Content_Types].xml", R"(<?xml version="1.0" encoding="UTF-8"?><Types xmlns="http://schemas.openxmlformats.org/package/2006/content-types"><Default Extension="rels" ContentType="application/vnd.openxmlformats-package.relationships+xml"/><Override PartName="/word/document.xml" ContentType="application/vnd.openxmlformats-officedocument.wordprocessingml.document.main+xml"/></Types>)"},
        {"_rels/.rels", R"(<?xml version="1.0" encoding="UTF-8"?><Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships"><Relationship Id="rId1" Type="http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument" Target="word/document.xml"/></Relationships>)"},
        {"word/document.xml", document}
    };
    QDataStream zip(&output);
    zip.setByteOrder(QDataStream::LittleEndian);
    constexpr quint16 zipVersion = 20;
    constexpr quint16 zipDate = 33; // 1980-01-01 in the ZIP header.
    for (auto& part : parts) {
        part.offset = quint32(output.pos());
        quint32 crc = 0xffffffffu;
        for (const unsigned char byte : part.bytes) {
            crc ^= byte;
            for (int bit = 0; bit < 8; ++bit)
                crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320u : 0u);
        }
        part.crc = ~crc;
        const auto size = quint32(part.bytes.size());
        zip << quint32(0x04034b50) << zipVersion << quint16(0) << quint16(0)
            << quint16(0) << zipDate << part.crc << size << size
            << quint16(part.name.size()) << quint16(0);
        zip.writeRawData(part.name.constData(), int(part.name.size()));
        zip.writeRawData(part.bytes.constData(), int(part.bytes.size()));
    }
    const auto directory = quint32(output.pos());
    for (const auto& part : parts) {
        const auto size = quint32(part.bytes.size());
        zip << quint32(0x02014b50) << zipVersion << zipVersion << quint16(0) << quint16(0)
            << quint16(0) << zipDate << part.crc << size << size << quint16(part.name.size())
            << quint16(0) << quint16(0) << quint16(0) << quint16(0) << quint32(0) << part.offset;
        zip.writeRawData(part.name.constData(), int(part.name.size()));
    }
    const auto directorySize = quint32(output.pos()) - directory;
    constexpr auto partCount = quint16(sizeof(parts) / sizeof(parts[0]));
    zip << quint32(0x06054b50) << quint16(0) << quint16(0) << partCount << partCount
        << directorySize << directory << quint16(0);
    return zip.status() == QDataStream::Ok;
}
}
