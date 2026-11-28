#include "assets/ignore_rules.h"

namespace yhde {

namespace {

bool match_class(const std::string &p, size_t &pi, char c, bool &ok) {
	// p[pi] is '['. On success pi is past the closing ']'.
	size_t i = pi + 1;
	bool negate = false;
	if (i < p.size() && (p[i] == '!' || p[i] == '^')) {
		negate = true;
		i++;
	}
	bool found = false;
	bool first = true;
	while (i < p.size() && (p[i] != ']' || first)) {
		first = false;
		char lo = p[i];
		if (lo == '\\' && i + 1 < p.size()) lo = p[++i];
		char hi = lo;
		if (i + 2 < p.size() && p[i + 1] == '-' && p[i + 2] != ']') {
			hi = p[i + 2];
			if (hi == '\\' && i + 3 < p.size()) {
				hi = p[i + 3];
				i++;
			}
			i += 2;
		}
		if (c >= lo && c <= hi) found = true;
		i++;
	}
	if (i >= p.size()) return false; // no closing ]: not a class
	pi = i + 1;
	ok = found != negate;
	return true;
}

bool match_at(const std::string &p, size_t pi, const std::string &s, size_t si) {
	while (pi < p.size()) {
		char c = p[pi];
		if (c == '*') {
			if (pi + 1 < p.size() && p[pi + 1] == '*') {
				// ** crosses folders. "**/" also matches no folder at all.
				pi += 2;
				bool slash = pi < p.size() && p[pi] == '/';
				if (slash) pi++;
				if (pi == p.size()) return true;
				for (size_t k = si; k <= s.size(); k++) {
					if ((!slash || k == si || s[k - 1] == '/') && match_at(p, pi, s, k)) return true;
				}
				return false;
			}
			pi++;
			for (size_t k = si;; k++) {
				if (match_at(p, pi, s, k)) return true;
				if (k == s.size() || s[k] == '/') return false;
			}
		}
		if (si == s.size()) return false;
		if (c == '?') {
			if (s[si] == '/') return false;
			pi++;
			si++;
			continue;
		}
		if (c == '[') {
			bool ok = false;
			size_t next = pi;
			if (s[si] != '/' && match_class(p, next, s[si], ok)) {
				if (!ok) return false;
				pi = next;
				si++;
				continue;
			}
		}
		if (c == '\\' && pi + 1 < p.size()) c = p[++pi];
		if (s[si] != c) return false;
		pi++;
		si++;
	}
	return si == s.size();
}

} // namespace

bool IgnoreRules::glob(const std::string &pattern, const std::string &text) {
	return match_at(pattern, 0, text, 0);
}

void IgnoreRules::parse(const std::string &text) {
	rules_.clear();
	size_t at = 0;
	while (at <= text.size()) {
		size_t end = text.find('\n', at);
		if (end == std::string::npos) end = text.size();
		std::string line = text.substr(at, end - at);
		at = end + 1;
		if (!line.empty() && line.back() == '\r') line.pop_back();
		// Trailing spaces are dropped unless escaped.
		while (!line.empty() && line.back() == ' ' && !(line.size() >= 2 && line[line.size() - 2] == '\\')) line.pop_back();
		if (line.empty() || line[0] == '#') continue;
		Rule r;
		if (line[0] == '!') {
			r.negate = true;
			line.erase(0, 1);
		} else if (line[0] == '\\' && line.size() > 1 && (line[1] == '!' || line[1] == '#')) {
			line.erase(0, 1);
		}
		if (!line.empty() && line.back() == '/') {
			r.dir_only = true;
			line.pop_back();
		}
		if (line.empty()) continue;
		r.anchored = line.find('/') != std::string::npos;
		if (line[0] == '/') line.erase(0, 1);
		if (line.empty()) continue;
		r.pattern = line;
		rules_.push_back(std::move(r));
	}
}

int IgnoreRules::verdict(const std::string &rel, bool is_dir) const {
	size_t slash = rel.rfind('/');
	std::string name = slash == std::string::npos ? rel : rel.substr(slash + 1);
	int out = 0;
	for (const Rule &r : rules_) {
		if (r.dir_only && !is_dir) continue;
		if (!glob(r.pattern, r.anchored ? rel : name)) continue;
		out = r.negate ? -1 : 1;
	}
	return out;
}

} // namespace yhde
