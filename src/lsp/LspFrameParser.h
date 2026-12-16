#pragma once

#include <QByteArray>
#include <QString>

#include <optional>

// Splits a byte stream into LSP messages ("Content-Length: n", blank line, n
// bytes of JSON), no matter how the bytes are cut into chunks.
class LspFrameParser {
public:
    static QByteArray encode(const QByteArray &content);

    void append(const QByteArray &chunk);

    // The content of the next complete message.
    std::optional<QByteArray> next();

    // Not empty after a broken header. There is no way to find the next message
    // then, so next() returns nothing from there on.
    const QString &error() const
    {
        return m_error;
    }

private:
    void readHeader();

    QByteArray m_buffer;
    std::optional<qsizetype> m_contentLength; // set once the header is read
    QString m_error;
};
