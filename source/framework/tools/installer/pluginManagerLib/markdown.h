#pragma once

#include <string>

namespace pluginManager::markdown
{
	// A product's README as RML, for the page that shows it: RmlUi reads no Markdown. The part of
	// Markdown a README uses - headings, paragraphs, lists, tables, code, quotes, rules, bold, italic,
	// links - each becomes an element with an md-* class the stylesheet gives its look, and anything
	// else stays text. Never raw HTML: a "<" in the text is a "<" on the page.
	//
	// A link keeps its target in href, for the page to open: RmlUi follows none by itself.
	std::string toRml(const std::string& _markdown);
}
