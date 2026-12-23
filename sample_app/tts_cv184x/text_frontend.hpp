#pragma once
#include <algorithm>
#include <fstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace ky50 {
struct Segment {
    std::string english;
    std::vector<std::string> syllables;
};

// make_mandarin.py emits two sorted ranges. Keep views into one read-only
// buffer instead of allocating a hash node and strings for every reading.
class Readings {
    std::string data;
    std::vector<std::string_view> single, phrase;
public:
    void load(const std::string& path) {
        if(!data.empty()) return;
        std::ifstream file(path,std::ios::binary|std::ios::ate);
        auto bytes=file.tellg();
        if(bytes<=0 || bytes>4*1024*1024) throw std::runtime_error("missing Mandarin dictionary");
        data.resize(size_t(bytes));
        if(!file.seekg(0).read(data.data(),bytes)) throw std::runtime_error("read Mandarin dictionary");
        std::string_view remaining(data);
        while(!remaining.empty()) {
            auto n=remaining.find('\n');
            auto row=remaining.substr(0,n);
            if(row.size()<5) throw std::runtime_error("bad dictionary");
            (row[3]=='\t'?single:phrase).push_back(row);
            if(n==remaining.npos) break;
            remaining.remove_prefix(n+1);
        }
    }
    std::string_view lookup(std::string_view key) const {
        const auto& rows=key.size()==3?single:phrase;
        auto it=std::lower_bound(rows.begin(),rows.end(),key);
        if(it==rows.end() || it->size()<=key.size() || (*it)[key.size()]!='\t' ||
           it->substr(0,key.size())!=key) return {};
        return it->substr(key.size()+1);
    }
};

// The keyboard emits ASCII and BMP Han characters. Punctuation also accepts
// Chinese UTF-8 stops so the standalone regression can use the original prompts.
inline std::vector<Segment> prepare(const std::string& input, const std::string& dictionary) {
    static const std::string digits[]={"零","一","二","三","四","五","六","七","八","九"};
    auto letter=[](unsigned char c) {return (c>='A'&&c<='Z')||(c>='a'&&c<='z');};
    std::vector<Segment> parts;
    Readings words;
    std::vector<std::string> units;
    for (size_t pos=0;pos<input.size();) {
        if (units.size()>=64) throw std::length_error("64 characters");
        unsigned char c=input[pos];
        size_t bytes=c<128?1:((c&0xf0)==0xe0?3:0);
        if (!bytes || pos+bytes>input.size()) throw std::runtime_error("unsupported UTF-8");
        units.push_back(input.substr(pos,bytes));
        pos+=bytes;
    }
    for (size_t i=0;i<units.size();) {
        auto u=units[i];
        if (letter(u[0])) {
            std::string text;
            while (i<units.size() && (letter(units[i][0]) ||
                (units[i]==" " && i+1<units.size() && letter(units[i+1][0]))))
                text+=units[i++];
            parts.push_back({text,{}});
        } else if ((u.size()==1 && (u[0]<'0'||u[0]>'9')) ||
                   u=="，"||u=="。"||u=="！"||u=="？"||u=="、") {
            ++i;
            if (!parts.empty() && parts.back().english.empty() &&
                parts.back().syllables.back()!="sp") parts.back().syllables.emplace_back("sp");
        } else {
            words.load(dictionary);
            const bool number=u.size()==1;
            std::string key;
            size_t matched=0;
            std::string_view reading;
            for (size_t j=i;j<units.size()&&j<i+6;++j) {
                if (!number && units[j].size()==1) break;
                key+=number?digits[u[0]-'0']:units[j];
                auto choice=words.lookup(key);
                if (!choice.empty()) {matched=j-i+1;reading=choice;}
                if (number) break;
            }
            if (reading.empty()) throw std::runtime_error("unknown Mandarin character");
            if (parts.empty() || !parts.back().english.empty() ||
                parts.back().syllables.size()+matched>12) parts.push_back({});
            auto& syllables=parts.back().syllables;
            size_t start=0;
            for (;;) {
                auto p=reading.find('|',start);
                syllables.emplace_back(reading.substr(start,p-start));
                if (p==std::string::npos) break;
                start=p+1;
            }
            i+=matched;
        }
    }
    if (parts.empty()) throw std::runtime_error("empty speech");
    for (auto& part:parts) if (part.english.empty()) {
        auto& s=part.syllables;
        for (size_t i=1;i<s.size();++i) {
            if (s[i-1].back()=='3' && s[i].back()=='3') s[i-1].back()='2';
            if (s[i-1]=="b u4" && s[i].back()=='4') s[i-1].back()='2';
        }
        if (s.back()!="sp") s.emplace_back("sp");
    }
    return parts;
}

inline std::vector<Segment> prepareGreeting(const std::string& name,const std::string& dictionary) {
    const auto first=name.find_first_not_of(" \r\n\t");
    if(first!=std::string::npos) {
        const auto last=name.find_last_not_of(" \r\n\t");
        try {
            return prepare("你好，"+name.substr(first,last-first+1)+"，识别成功",dictionary);
        } catch(const std::runtime_error&) {
            // An imported name may contain characters missing from the IME.
            // Resolve the fallback before streaming any audio.
        }
    }
    return prepare("你好，识别成功",dictionary);
}
} // namespace ky50
