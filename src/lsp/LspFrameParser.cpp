#include "LspFrameParser.h"

#include <utility>

namespace {
constexpr qsizetype kMaxHeaderBytes = 4096;
constexpr qsizetype kMaxContentBytes = 64 * 1024 * 1024;
} // namespace

QByteArray LspFrameParser::encode(const QByteArray &content)
{
    return "Content-Length: " + QByteArray::number(content.size()) + "\r\n\r\n" + content;
}

void LspFrameParser::append(const QByteArray &chunk)
{
    if (m_error.isEmpty())
        m_buffer.append(chunk);
}

std::optional<QByteArray> LspFrameParser::next()
{
    if (!m_contentLength)
        readHeader();
    if (!m_contentLength || m_buffer.size() < *m_contentLength)
        return std::nullopt;
    const qsizetype length = *std::exchange(m_contentLength, std::nullopt);
    QByteArray content = m_buffer.first(length);
    m_buffer.remove(0, length);
    return content;
}

void LspFrameParser::readHeader()
{
    const qsizetype end = m_buffer.indexOf("\r\n\r\n");
    if (end < 0 && m_buffer.size() <= kMaxHeaderBytes)
        return;

    if (end >= 0 && end <= kMaxHeaderBytes) {
        const QByteArray header = m_buffer.first(end);
        for (qsizetype start = 0; start < header.size();) {
            qsizetype lineEnd = header.indexOf("\r\n", start);
            if (lineEnd < 0)
                lineEnd = header.size();
            const QByteArray line = header.sliced(start, lineEnd - start);
            start = lineEnd + 2;
            const qsizetype colon = line.indexOf(':');
            if (colon < 0 || line.first(colon).trimmed().toLower() != "content-length")
                continue;
            bool ok = false;
            const qlonglong length = line.sliced(colon + 1).trimmed().toLongLong(&ok);
            if (ok && length >= 0 && length <= kMaxContentBytes)
                m_contentLength = length;
        }
    }
    if (!m_contentLength) {
        m_error = QStringLiteral("invalid message header");
        m_buffer.clear();
        return;
    }
    m_buffer.remove(0, end + 4);
}
