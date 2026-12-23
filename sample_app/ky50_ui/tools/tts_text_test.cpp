#include "../../tts_cv184x/text_frontend.hpp"
#include <cassert>
#include <iostream>
#include <sstream>
#include <set>
using namespace ky50;
int main(int argc,char **argv) {
    assert(argc==3);
    std::ifstream vocab(argv[2]);
    std::set<std::string> labels;
    std::string token,line;
    int number;
    while(vocab>>token>>number)labels.insert(token);
    std::ifstream dict(argv[1]);
    Readings readings;
    readings.load(argv[1]);
    size_t n=0;
    while(std::getline(dict,line)) {
        unsigned len=line.find('\t');
        std::string sequence=line.substr(len+1);
        assert(readings.lookup(line.substr(0,len))==sequence);
        assert(len%3==0 && (size_t)std::count(sequence.begin(),sequence.end(),'|')+1==len/3);
        std::replace(sequence.begin(),sequence.end(),'|',' ');
        std::istringstream input(sequence);
        while(input>>token) {
            if(token.back()>='0'&&token.back()<='5')token.pop_back();
            if(!labels.count(token))std::cerr<<line<<" missing "<<token<<"\n";
            assert(labels.count(token));
        }
        ++n;
    }
    assert(n>=6756);
    auto p=prepare("您好，识别成功，请开门。",argv[1]);
    assert(p.size()==1);
    std::string y;
    for(auto &v:p[0].syllables)y+=v+" ";
    assert(y=="n in2 h ao3 sp sh iii2 b ie2 ch eng2 g ong1 sp q ing3 k ai1 m en2 sp ");
    p=prepare("重庆 Hello world 0012",argv[1]);
    assert(p.size()==3 && p[0].syllables[0]=="ch ong2" && p[1].english=="Hello world");
    assert((p[2].syllables==std::vector<std::string>{"l ing2","l ing2","i1","er4","sp"}));
    assert(prepare(std::string(64,'3'),argv[1]).size()>1);
    auto empty=prepare("你好，识别成功",argv[1]);
    for(const auto& name:{"","  ","　","😊"}) {
        auto g=prepareGreeting(name,argv[1]);
        assert(g.size()==1 && g[0].syllables==empty[0].syllables);
    }
    auto named=prepareGreeting(" 张三 ",argv[1]);
    assert(named.size()==1 && named[0].syllables==prepare("你好，张三，识别成功",argv[1])[0].syllables);
    auto mixed=prepareGreeting("Alice 08",argv[1]);
    assert(mixed.size()==3 && mixed[1].english=="Alice" && mixed[2].syllables[0]=="l ing2");
    std::string full;
    for(int i=0;i<32;i++)full+="张";
    assert(prepareGreeting(full,argv[1]).size()>=3);
    std::cout<<"PASS greetings: named, missing, whitespace, fallback, mixed, 32 characters\n";
    for(auto& bad:std::vector<std::string>{""," .. ",std::string(65,'1'),"\xff"}) {
        try { prepare(bad,argv[1]);assert(false); }catch(const std::exception&){}
    }
    std::cout<<"PASS "<<n<<" readings, reference, mixed text, digits, limits\n";
}
