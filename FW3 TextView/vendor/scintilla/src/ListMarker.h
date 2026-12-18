#pragma once

namespace Scintilla::Internal {

// Byte offsets relative to the first non-indentation character.
// List markers require a separator. Markdown quote prefixes may omit it.
struct ListMarker {
	int digits = 0;
	int body = 0;
};

template <typename Read>
ListMarker ParseListMarker(Read at) noexcept {
	int i = 0;
	int digits = 0;
	if (at(0) == '>') {
		do {
			++i;
			while (IsSpaceOrTab(at(i))) ++i;
		} while (at(i) == '>');
		return {0, i};
	}
	if (at(0) == '\xE2' && at(1) == '\x80' && at(2) == '\xA2') {
		i = 3; // U+2022
	} else if (at(0) == '-' || at(0) == '*' || at(0) == '+') {
		i = 1;
	} else {
		while (i < 9 && at(i) >= '0' && at(i) <= '9') ++i;
		if (!i || (at(i) != '.' && at(i) != ')')) return {};
		digits = i++;
	}
	if (!IsSpaceOrTab(at(i))) return {};
	while (IsSpaceOrTab(at(i))) ++i;
	return {digits, i};
}

}
