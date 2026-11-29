#pragma once

class C_ImMMenuTextMultiColorClip
{
public:
	ImVec2 m_Offset;
	ImVec4 m_Clip;

	C_ImMMenuTextMultiColorClip() { }
	C_ImMMenuTextMultiColorClip(ImVec2 p_Offset, ImVec4 p_Clip)
	{
		m_Offset = p_Offset;
		m_Clip = p_Clip;
	}
};

/*
*	Example: "{FF0000}Red {00FF00}Green {0000FF}Blue"
*/
class C_ImMMenuTextMultiColor
{
public:
	std::vector<std::string> m_Strings;
	std::vector<ImU32> m_Colors;

	C_ImMMenuTextMultiColor() { }
	C_ImMMenuTextMultiColor(std::string p_Text)
	{
		Initialize(p_Text);
	}

	ImVec2 CalcTextSize(ImFont* p_Font, float p_FontSize = 16.f)
	{
		std::string sFullStr;
		for (auto& sStr : m_Strings) {
			sFullStr += sStr;
		}

		const char* szTextBegin = sFullStr.c_str();
		const char* szTextEnd = &szTextBegin[sFullStr.size()];
		return p_Font->CalcTextSizeA(p_FontSize, FLT_MAX, 0.f, szTextBegin, szTextEnd);
	}

	size_t GetCount()
	{
		return ImMin(m_Strings.size(), m_Colors.size());
	}

	__inline void Push(std::string p_Text, ImU32 p_Color)
	{
		m_Strings.emplace_back(p_Text);
		m_Colors.emplace_back(p_Color);
	}

	void Initialize(std::string p_Text)
	{
		m_Strings.clear();
		m_Colors.clear();

		int c[4] = { 255, 255, 255, 255 };
		const auto hex = [](char ch) {
			return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f') || (ch >= 'A' && ch <= 'F');
		};
		const auto tokenLen = [&](const std::string& s, size_t pos) -> size_t {
			size_t close = s.find('}', pos + 1);
			if (close == std::string::npos) return 0;
			size_t len = close - pos - 1;
			if (len != 6 && len != 8) return 0;
			for (size_t k = 1; k <= len; ++k) if (!hex(s[pos + k])) return 0;
			return len;
		};
		const auto parse = [&](const std::string& s, size_t pos, size_t len) {
			c[0] = c[1] = c[2] = 255; c[3] = 255;
			sscanf_s(&s[pos + 1], "%02x%02x%02x", &c[0], &c[1], &c[2]);
			if (len == 8) sscanf_s(&s[pos + 7], "%02x", &c[3]);
		};
		const auto color = [&]() { return IM_COL32(c[0], c[1], c[2], c[3]); };

		size_t pos = 0;
		while (pos < p_Text.size()) {
			size_t open = p_Text.find('{', pos);
			if (open == std::string::npos) { Push(p_Text.substr(pos), color()); return; }
			size_t len = tokenLen(p_Text, open);
			Push(p_Text.substr(pos, open - pos), color());
			if (!len) { Push(p_Text.substr(open), color()); return; }
			parse(p_Text, open, len);
			pos = open + len + 2;
		}
		Push(p_Text, color());
	}

	void Draw(ImDrawList* p_DrawList, ImFont* p_Font, float p_FontSize, ImVec2 p_Pos, C_ImMMenuTextMultiColorClip* p_TextClip = nullptr, ImU32 p_Override = 0)
	{
		if (p_TextClip) {
			p_Pos.x += p_TextClip->m_Offset.x;
		p_Pos.y += p_TextClip->m_Offset.y;
		}

		ImVec2 vInitialPos = p_Pos;
		ImVec4* pClip = (p_TextClip ? &p_TextClip->m_Clip : nullptr);
		size_t sCount = GetCount();

		for (size_t i = 0; sCount > i; ++i)
		{
			std::string sString = m_Strings[i];
			while (1)
			{
				size_t sNewlinePos = sString.find_first_of('\n');
				if (sNewlinePos == std::string::npos) {
					break;
				}

				p_DrawList->AddText(p_Font, p_FontSize, p_Pos, m_Colors[i], &sString.substr(0, sNewlinePos)[0], nullptr, 0.f, pClip);
				p_Pos.x = vInitialPos.x;
				p_Pos.y += p_FontSize;

				sString.erase(0, sNewlinePos + 1);
			}

			auto pCString = sString.c_str();
			{
				p_DrawList->AddText(p_Font, p_FontSize, p_Pos, (p_Override ? p_Override : m_Colors[i]), pCString, nullptr, 0.f, pClip);
				p_Pos.x += p_Font->CalcTextSizeA(p_FontSize, FLT_MAX, 0.f, pCString).x;
			}
		}
	}
};