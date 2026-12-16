#include "markdown.h"

#include <algorithm>
#include <cctype>
#include <string_view>
#include <vector>

namespace pluginManager::markdown
{
	namespace
	{
		using Lines = std::vector<std::string>;

		constexpr auto npos = std::string::npos;

		std::string escape(const std::string_view _text)
		{
			std::string out;
			out.reserve(_text.size());

			for (const auto c : _text)
			{
				switch (c)
				{
				case '&': out += "&amp;"; break;
				case '<': out += "&lt;"; break;
				case '>': out += "&gt;"; break;
				case '"': out += "&quot;"; break;
				case '\t': out += ' '; break;
				default: out += c; break;
				}
			}

			return out;
		}

		bool isSpace(const char _c) { return _c == ' ' || _c == '\t' || _c == '\n'; }
		bool isAlnum(const char _c) { return std::isalnum(static_cast<unsigned char>(_c)) != 0; }
		bool isPunct(const char _c) { return std::ispunct(static_cast<unsigned char>(_c)) != 0; }
		bool isBlank(const std::string& _line) { return _line.find_first_not_of(" \t") == npos; }

		std::string trim(const std::string& _s)
		{
			const auto begin = _s.find_first_not_of(" \t");
			if (begin == npos)
				return {};
			return _s.substr(begin, _s.find_last_not_of(" \t") - begin + 1);
		}

		std::string trimLeft(const std::string& _s)
		{
			const auto begin = _s.find_first_not_of(" \t");
			return begin == npos ? std::string() : _s.substr(begin);
		}

		size_t runLength(const std::string& _s, const size_t _at, const char _c)
		{
			size_t n = 0;
			while (_at + n < _s.size() && _s[_at + n] == _c)
				++n;
			return n;
		}

		// In columns, a tab to the next multiple of four.
		size_t indentOf(const std::string& _line)
		{
			size_t column = 0;

			for (const auto c : _line)
			{
				if (c == ' ')
					++column;
				else if (c == '\t')
					column += 4 - column % 4;
				else
					break;
			}

			return column;
		}

		// The line without its first _columns columns of indentation, as far as it has them.
		std::string dedent(const std::string& _line, const size_t _columns)
		{
			size_t column = 0;
			size_t i = 0;

			while (i < _line.size() && column < _columns && (_line[i] == ' ' || _line[i] == '\t'))
			{
				column += _line[i] == '\t' ? 4 - column % 4 : 1;
				++i;
			}

			// What a tab reached beyond is kept, as spaces.
			return std::string(column > _columns ? column - _columns : 0, ' ') + _line.substr(i);
		}

		// What a link opens. An address without a scheme is a web address, which is what it was meant
		// as: a path relative to the repository the README is in means nothing here.
		std::string linkTarget(const std::string& _destination)
		{
			auto url = trim(_destination);

			if (url.size() > 1 && url.front() == '<' && url.back() == '>')
				url = url.substr(1, url.size() - 2);
			else if (const auto space = url.find_first_of(" \t"); space != npos)
				url.resize(space);	// a title after it, [text](url "title")

			const auto slash = url.find('/');

			if (url.find("://") == npos && url.rfind("mailto:", 0) != 0 && slash != npos && slash > 0)
			{
				// github.com/someone, not docs/guide.md: a host has a dot and ends in letters.
				const auto host = url.substr(0, slash);
				const auto tld = host.substr(host.rfind('.') == npos ? host.size() : host.rfind('.') + 1);

				if (!tld.empty() && std::all_of(tld.begin(), tld.end(), [](const char _c) { return std::isalpha(static_cast<unsigned char>(_c)) != 0; }))
					url = "https://" + url;
			}

			return url;
		}

		std::string link(const std::string& _url, const std::string& _rml)
		{
			return "<span class=\"md-link\" href=\"" + escape(_url) + "\">" + _rml + "</span>";
		}

		// Where the bracket that _open opens is closed, counting the ones in between.
		size_t closing(const std::string& _s, const size_t _open, const char _openChar, const char _closeChar)
		{
			int depth = 0;

			for (auto i = _open; i < _s.size(); ++i)
			{
				if (_s[i] == '\\')
					++i;
				else if (_s[i] == _openChar)
					++depth;
				else if (_s[i] == _closeChar && --depth == 0)
					return i;
			}

			return npos;
		}

		std::string inlineRml(const std::string& _s);

		// Emphasis: ** or __ for bold, * or _ for italic. Opened only before text and closed only after
		// it, and an underscore only between words, so snake_case and "2 * 3" stay as they are.
		bool emphasis(const std::string& _s, size_t& _i, std::string& _out)
		{
			const auto c = _s[_i];
			const auto run = runLength(_s, _i, c);
			const size_t length = run >= 2 ? 2 : 1;
			const auto start = _i + length;

			if (start >= _s.size() || isSpace(_s[start]))
				return false;

			if (c == '_' && _i > 0 && isAlnum(_s[_i - 1]))
				return false;

			const std::string delimiter(length, c);

			for (auto at = _s.find(delimiter, start + 1); at != npos; at = _s.find(delimiter, at + 1))
			{
				// The end of a longer run, so that ***both*** closes the bold after the italic inside it.
				const auto closeRun = runLength(_s, at, c);

				if (length == 1 && closeRun == 2)
				{
					at += 1;
					continue;
				}

				const auto close = at + closeRun - length;

				if (isSpace(_s[close - 1]))
				{
					at += closeRun - 1;
					continue;
				}

				if (c == '_' && close + length < _s.size() && isAlnum(_s[close + length]))
				{
					at += closeRun - 1;
					continue;
				}

				const auto* cls = length == 2 ? "md-strong" : "md-em";
				_out += std::string("<span class=\"") + cls + "\">" + inlineRml(_s.substr(start, close - start)) + "</span>";
				_i = close + length;
				return true;
			}

			return false;
		}

		bool codeSpan(const std::string& _s, size_t& _i, std::string& _out)
		{
			const auto length = runLength(_s, _i, '`');

			for (auto at = _i + length; at < _s.size();)
			{
				if (_s[at] != '`')
				{
					++at;
					continue;
				}

				const auto run = runLength(_s, at, '`');

				if (run != length)
				{
					at += run;
					continue;
				}

				auto code = _s.substr(_i + length, at - _i - length);
				std::replace(code.begin(), code.end(), '\n', ' ');

				if (code.size() > 2 && code.front() == ' ' && code.back() == ' ' && !isBlank(code))
					code = code.substr(1, code.size() - 2);

				_out += "<span class=\"md-code\">" + escape(code) + "</span>";
				_i = at + length;
				return true;
			}

			return false;
		}

		// [text](url), and ![text](url) as its text: the page shows no pictures.
		bool linkOrImage(const std::string& _s, size_t& _i, std::string& _out)
		{
			const bool image = _s[_i] == '!';
			const auto open = _i + (image ? 1 : 0);
			const auto close = closing(_s, open, '[', ']');

			if (close == npos || close + 1 >= _s.size() || _s[close + 1] != '(')
				return false;

			const auto end = closing(_s, close + 1, '(', ')');

			if (end == npos)
				return false;

			const auto text = inlineRml(_s.substr(open + 1, close - open - 1));

			_out += image ? text : link(linkTarget(_s.substr(close + 2, end - close - 2)), text);
			_i = end + 1;
			return true;
		}

		bool startsWebAddress(const std::string& _s, const size_t _i)
		{
			return _s.compare(_i, 7, "http://") == 0 || _s.compare(_i, 8, "https://") == 0;
		}

		// <https://...>, and an address that is just written out, as GitHub links both.
		bool autolink(const std::string& _s, size_t& _i, std::string& _out)
		{
			if (_s[_i] == '<')
			{
				const auto end = _s.find('>', _i);

				if (end == npos)
					return false;

				const auto url = _s.substr(_i + 1, end - _i - 1);

				if ((!startsWebAddress(url, 0) && url.rfind("mailto:", 0) != 0) || url.find_first_of(" \t\n<") != npos)
					return false;

				_out += link(url, escape(url.rfind("mailto:", 0) == 0 ? url.substr(7) : url));
				_i = end + 1;
				return true;
			}

			if (!startsWebAddress(_s, _i) || (_i > 0 && isAlnum(_s[_i - 1])))
				return false;

			auto end = _s.find_first_of(" \t\n<", _i);
			if (end == npos)
				end = _s.size();

			// Punctuation after it ends the sentence, not the address - a closing parenthesis too,
			// unless the address opened one.
			const auto unbalanced = [&]
			{
				const auto address = std::string_view(_s).substr(_i, end - _i);
				return std::count(address.begin(), address.end(), '(') < std::count(address.begin(), address.end(), ')');
			};

			while (end > _i && (std::string_view(".,:;!?'\"*_").find(_s[end - 1]) != std::string_view::npos ||
				(_s[end - 1] == ')' && unbalanced())))
			{
				--end;
			}

			const auto url = _s.substr(_i, end - _i);
			_out += link(url, escape(url));
			_i = end;
			return true;
		}

		std::string inlineRml(const std::string& _s)
		{
			std::string out;
			size_t i = 0;

			while (i < _s.size())
			{
				const auto c = _s[i];

				if (c == '\\' && i + 1 < _s.size())
				{
					// At the end of a line it breaks it there, before punctuation it keeps it as it is.
					if (_s[i + 1] == '\n')
					{
						out += "<br/>";
						i += 2;
						continue;
					}

					if (isPunct(_s[i + 1]))
					{
						out += escape(std::string_view(&_s[i + 1], 1));
						i += 2;
						continue;
					}
				}

				if (c == '`' && codeSpan(_s, i, out))
					continue;

				if ((c == '*' || c == '_') && emphasis(_s, i, out))
					continue;

				if ((c == '[' || (c == '!' && i + 1 < _s.size() && _s[i + 1] == '[')) && linkOrImage(_s, i, out))
					continue;

				if ((c == '<' || c == 'h') && autolink(_s, i, out))
					continue;

				if (c == '\n')
				{
					// Two spaces at the end of a line break it there, otherwise lines run on.
					const auto spaces = out.size() - (out.find_last_not_of(' ') + 1);
					out.resize(out.size() - spaces);
					out += spaces >= 2 ? "<br/>" : " ";
					++i;
					continue;
				}

				// A run that did not open anything is text, all of it: its second character must not
				// try again what the first could not.
				const auto run = (c == '*' || c == '_' || c == '`') ? runLength(_s, i, c) : 1;
				out += escape(_s.substr(i, run));
				i += run;
			}

			return out;
		}

		size_t headingLevel(const std::string& _line)
		{
			if (indentOf(_line) > 3)
				return 0;

			const auto text = trimLeft(_line);
			const auto level = runLength(text, 0, '#');

			if (level == 0 || level > 6 || (text.size() > level && text[level] != ' ' && text[level] != '\t'))
				return 0;

			return level;
		}

		bool isFence(const std::string& _line, std::string* _fence)
		{
			if (indentOf(_line) > 3)
				return false;

			const auto text = trimLeft(_line);

			if (text.empty() || (text[0] != '`' && text[0] != '~'))
				return false;

			const auto length = runLength(text, 0, text[0]);

			// A backtick in what follows makes it inline code, not a fence.
			if (length < 3 || (text[0] == '`' && text.find('`', length) != npos))
				return false;

			if (_fence)
				*_fence = text.substr(0, length);

			return true;
		}

		bool isRule(const std::string& _line)
		{
			if (indentOf(_line) > 3)
				return false;

			char kind = 0;
			size_t count = 0;

			for (const auto c : _line)
			{
				if (c == ' ' || c == '\t')
					continue;

				if ((c != '-' && c != '*' && c != '_') || (kind && c != kind))
					return false;

				kind = c;
				++count;
			}

			return count >= 3;
		}

		bool isQuote(const std::string& _line)
		{
			return indentOf(_line) <= 3 && trimLeft(_line).rfind('>', 0) == 0;
		}

		bool isCommentStart(const std::string& _line)
		{
			return trimLeft(_line).rfind("<!--", 0) == 0;
		}

		struct ListItem
		{
			bool ordered = false;
			int number = 1;
			size_t contentIndent = 0;	// how far the lines that belong to it are indented
			std::string text;			// what follows the marker
		};

		bool listItem(const std::string& _line, ListItem& _item)
		{
			const auto indent = indentOf(_line);

			if (indent > 3)
				return false;

			const auto text = dedent(_line, indent);
			size_t marker = 0;

			if (!text.empty() && (text[0] == '-' || text[0] == '*' || text[0] == '+'))
			{
				_item.ordered = false;
				marker = 1;
			}
			else
			{
				const auto digits = text.find_first_not_of("0123456789");

				if (digits == 0 || digits == npos || digits > 9 || (text[digits] != '.' && text[digits] != ')'))
					return false;

				_item.ordered = true;
				_item.number = std::stoi(text.substr(0, digits));
				marker = digits + 1;
			}

			if (marker < text.size() && text[marker] != ' ' && text[marker] != '\t')
				return false;

			const auto rest = text.substr(marker);
			const auto spaces = indentOf(rest);

			// Further in than four is code in the item, and one space of it is the gap after the marker.
			const auto gap = (isBlank(rest) || spaces > 4) ? 1 : spaces;

			_item.contentIndent = indent + marker + gap;
			_item.text = isBlank(rest) ? std::string() : dedent(rest, gap);
			return true;
		}

		std::vector<std::string> tableCells(const std::string& _row)
		{
			auto text = trim(_row);

			if (!text.empty() && text.front() == '|')
				text.erase(0, 1);

			if (!text.empty() && text.back() == '|' && (text.size() < 2 || text[text.size() - 2] != '\\'))
				text.pop_back();

			std::vector<std::string> cells;
			std::string cell;

			for (size_t i = 0; i < text.size(); ++i)
			{
				// \| is a | in the cell, also inside code: GitHub takes it out before anything else.
				if (text[i] == '\\' && i + 1 < text.size() && text[i + 1] == '|')
				{
					cell += '|';
					++i;
				}
				else if (text[i] == '|')
				{
					cells.push_back(trim(cell));
					cell.clear();
				}
				else
				{
					cell += text[i];
				}
			}

			cells.push_back(trim(cell));
			return cells;
		}

		// A row of cells with a row under it that says where each column is aligned: | --- | :-: |
		bool isTableStart(const Lines& _lines, const size_t _i)
		{
			if (_i + 1 >= _lines.size() || indentOf(_lines[_i]) > 3 || _lines[_i].find('|') == npos)
				return false;

			const auto& delimiter = _lines[_i + 1];

			if (delimiter.find('-') == npos || delimiter.find_first_not_of(" \t|:-") != npos)
				return false;

			const auto cells = tableCells(delimiter);

			for (auto cell : cells)
			{
				if (!cell.empty() && cell.front() == ':')
					cell.erase(0, 1);
				if (!cell.empty() && cell.back() == ':')
					cell.pop_back();
				if (cell.empty() || cell.find_first_not_of('-') != npos)
					return false;
			}

			return cells.size() == tableCells(_lines[_i]).size();
		}

		std::string blocks(const Lines& _lines)
		{
			std::string out;
			size_t i = 0;
			const auto count = _lines.size();

			// Whether a line ends the paragraph before it by starting something else.
			const auto startsBlock = [&](const size_t _at)
			{
				const auto& line = _lines[_at];
				ListItem item;
				return isBlank(line) || headingLevel(line) || isFence(line, nullptr) || isQuote(line) || isRule(line) ||
					listItem(line, item) || isTableStart(_lines, _at) || isCommentStart(line);
			};

			const auto skipBlank = [&](size_t _at)
			{
				while (_at < count && isBlank(_lines[_at]))
					++_at;
				return _at;
			};

			while (i < count)
			{
				const auto& line = _lines[i];

				if (isBlank(line))
				{
					++i;
					continue;
				}

				// Notes to whoever edits the file, which GitHub does not show either.
				if (isCommentStart(line))
				{
					while (i < count && _lines[i].find("-->") == npos)
						++i;
					++i;
					continue;
				}

				std::string fence;

				if (isFence(line, &fence))
				{
					const auto indent = indentOf(line);
					std::string code;

					for (++i; i < count; ++i)
					{
						std::string end;

						if (isFence(_lines[i], &end) && end[0] == fence[0] && end.size() >= fence.size() && trim(_lines[i]) == end)
						{
							++i;
							break;
						}

						code += (code.empty() ? "" : "\n") + escape(dedent(_lines[i], indent));
					}

					out += "<div class=\"md-pre\">" + code + "</div>";
					continue;
				}

				if (const auto level = headingLevel(line))
				{
					auto text = trim(trimLeft(line).substr(level));

					// The closing #s some write, after a space.
					if (const auto end = text.find_last_not_of('#'); end == npos)
						text.clear();
					else if (end + 1 < text.size() && (text[end] == ' ' || text[end] == '\t'))
						text = trim(text.substr(0, end));

					out += "<div class=\"md-h" + std::to_string(std::min<size_t>(level, 4)) + "\">" + inlineRml(text) + "</div>";
					++i;
					continue;
				}

				if (isRule(line))
				{
					out += "<div class=\"md-hr\"></div>";
					++i;
					continue;
				}

				if (isQuote(line))
				{
					Lines quoted;

					for (; i < count && isQuote(_lines[i]); ++i)
					{
						auto text = trimLeft(_lines[i]).substr(1);
						if (!text.empty() && text[0] == ' ')
							text.erase(0, 1);
						quoted.push_back(text);
					}

					out += "<div class=\"md-quote\">" + blocks(quoted) + "</div>";
					continue;
				}

				if (isTableStart(_lines, i))
				{
					const auto head = tableCells(_lines[i]);
					std::vector<std::string> align;

					for (const auto& cell : tableCells(_lines[i + 1]))
					{
						const auto left = cell.front() == ':';
						const auto right = cell.back() == ':';
						align.emplace_back(left && right ? " md-center" : right ? " md-right" : "");
					}

					const auto row = [&](const std::vector<std::string>& _cells, const char* _class)
					{
						std::string rml = "<tr>";
						for (size_t c = 0; c < head.size(); ++c)
							rml += std::string("<td class=\"") + _class + align[c] + "\">" + (c < _cells.size() ? inlineRml(_cells[c]) : "") + "</td>";
						return rml + "</tr>";
					};

					auto rml = "<table class=\"md-table\">" + row(head, "md-th");

					for (i += 2; i < count && !isBlank(_lines[i]) && _lines[i].find('|') != npos && !startsBlock(i); ++i)
						rml += row(tableCells(_lines[i]), "md-td");

					out += rml + "</table>";
					continue;
				}

				ListItem item;

				if (listItem(line, item))
				{
					const auto ordered = item.ordered;
					auto number = item.number;

					while (i < count && listItem(_lines[i], item) && item.ordered == ordered)
					{
						Lines content{item.text};

						// Its own lines: indented to its text, with blank lines between them, or a
						// paragraph that simply goes on without the indentation.
						for (++i; i < count;)
						{
							const auto& next = _lines[i];

							if (isBlank(next))
							{
								const auto after = skipBlank(i);

								if (after == count || indentOf(_lines[after]) < item.contentIndent)
									break;

								content.insert(content.end(), after - i, std::string());
								i = after;
							}
							else if (indentOf(next) >= item.contentIndent)
							{
								content.push_back(dedent(next, item.contentIndent));
								++i;
							}
							else if (!isBlank(content.back()) && !startsBlock(i))
							{
								content.push_back(trimLeft(next));
								++i;
							}
							else
							{
								break;
							}
						}

						const auto marker = ordered ? std::to_string(number++) + "." : std::string("\xE2\x80\xA2");
						out += "<div class=\"md-li\"><span class=\"md-marker\">" + marker + "</span>" + blocks(content) + "</div>";

						// Blank lines and then the next item: still the same list.
						ListItem next;
						const auto after = skipBlank(i);
						if (after < count && listItem(_lines[after], next) && next.ordered == ordered)
							i = after;
						else
							break;
					}
					continue;
				}

				// A paragraph: lines that go on until something else starts.
				auto text = trimLeft(line);
				std::string heading;

				for (++i; i < count && !isBlank(_lines[i]); ++i)
				{
					// Underlined with = or -, the paragraph is a heading.
					const auto underline = trim(_lines[i]);

					if (indentOf(_lines[i]) <= 3 && !underline.empty() && underline.find_first_not_of(underline[0]) == npos &&
						(underline[0] == '=' || underline[0] == '-'))
					{
						heading = underline[0] == '=' ? "md-h1" : "md-h2";
						++i;
						break;
					}

					if (startsBlock(i))
						break;

					text += '\n' + trimLeft(_lines[i]);
				}

				out += "<div class=\"" + (heading.empty() ? std::string("md-p") : heading) + "\">" + inlineRml(trim(text)) + "</div>";
			}

			return out;
		}
	}

	std::string toRml(const std::string& _markdown)
	{
		Lines lines;
		size_t start = _markdown.rfind("\xEF\xBB\xBF", 0) == 0 ? 3 : 0;

		while (start <= _markdown.size())
		{
			auto end = _markdown.find('\n', start);
			if (end == npos)
				end = _markdown.size();

			auto line = _markdown.substr(start, end - start);
			if (!line.empty() && line.back() == '\r')
				line.pop_back();

			lines.push_back(std::move(line));
			start = end + 1;
		}

		return blocks(lines);
	}
}
