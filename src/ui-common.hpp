// Small shared UI helpers: severity colours and formatting.
#pragma once

#include "advisor.hpp"

#include <QColor>
#include <QString>

namespace msd {

inline QColor SeverityColor(Severity s)
{
	switch (s) {
	case Severity::Problem:
		return QColor(0xf8, 0x51, 0x49);
	case Severity::Warning:
		return QColor(0xe3, 0xa0, 0x08);
	case Severity::Info:
		return QColor(0x4c, 0x9a, 0xff);
	default:
		return QColor(0x3f, 0xb9, 0x50);
	}
}

inline QString SeverityIcon(Severity s)
{
	switch (s) {
	case Severity::Problem:
		return QStringLiteral("✖"); // heavy X
	case Severity::Warning:
		return QStringLiteral("⚠"); // warning sign
	case Severity::Info:
		return QStringLiteral("ℹ"); // info
	default:
		return QStringLiteral("✔"); // check
	}
}

inline QString FormatMbps(double kbps)
{
	return QString::number(kbps / 1000.0, 'f', kbps >= 100000 ? 0 : 1) + " Mbps";
}

inline QString FormatKbps(double kbps)
{
	return QString::number((int)(kbps + 0.5)) + " kbps";
}

inline QString FormatDuration(long long secs)
{
	long long h = secs / 3600, m = (secs / 60) % 60, s = secs % 60;
	return QString("%1:%2:%3").arg(h).arg(m, 2, 10, QChar('0')).arg(s, 2, 10, QChar('0'));
}

inline QString FindingHtml(const Finding &f, bool withDetail = true)
{
	QString html = QString("<span style='color:%1'>%2</span> <b>%3</b>")
			       .arg(SeverityColor(f.severity).name(), SeverityIcon(f.severity),
				    QString::fromStdString(f.title).toHtmlEscaped());
	if (withDetail && !f.detail.empty())
		html += "<br><span style='opacity:0.8'>" + QString::fromStdString(f.detail).toHtmlEscaped() + "</span>";
	return html;
}

} // namespace msd
