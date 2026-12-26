// 拼音拆分纯逻辑：覆盖 6 字母音节、多拆分方案、边界与纠错变体。
#include <iostream>
#include <string>
#include <unordered_set>
#include <vector>
#include "IME/PinyinSplit.hpp"

namespace
{
int failures = 0;
void check(bool ok, const std::string &name, const std::string &extra = "")
{
    std::cout << (ok ? "PASS " : "FAIL ") << name;
    if (!ok) { std::cout << "  " << extra; ++failures; }
    std::cout << "\n";
}

std::string join(const std::vector<std::string> &parts)
{
    std::string text;
    for (const auto &part : parts)
    {
        if (!text.empty()) text += "|";
        text += part;
    }
    return text;
}

// 真实音节表里与本题相关的部分（含 6 字母的 zhuang/chuang/shuang）
std::unordered_set<std::string> buildUnits()
{
    return {
        "a", "an", "ang", "ao", "ba", "bai", "ban", "bang", "bei", "ben", "beng",
        "bi", "bian", "biao", "bie", "bin", "bing", "bo", "bu",
        "c", "ca", "cai", "can", "cang", "cao", "ce", "cen", "ceng", "cha", "chai",
        "chan", "chang", "chao", "che", "chen", "cheng", "chi", "chong", "chou",
        "chu", "chua", "chuai", "chuan", "chuang", "chui", "chun", "chuo", "ci",
        "cong", "cou", "cu", "cuan", "cui", "cun", "cuo",
        "da", "dai", "dan", "dang", "dao", "de", "deng", "di", "dian", "diao",
        "die", "ding", "diu", "dong", "dou", "du", "duan", "dui", "dun", "duo",
        "e", "en", "er",
        "fa", "fan", "fang", "fei", "fen", "feng", "fo", "fou", "fu",
        "g", "ga", "gai", "gan", "gang", "gao", "ge", "gen", "geng", "gong",
        "gou", "gu", "gua", "guai", "guan", "guang", "gui", "gun", "guo",
        "h", "ha", "hai", "han", "hang", "hao", "he", "hen", "heng", "hong",
        "hou", "hu", "hua", "huai", "huan", "huang", "hui", "hun", "huo",
        "ji", "jia", "jian", "jiang", "jiao", "jie", "jin", "jing", "jiong",
        "jiu", "ju", "juan", "jue", "jun",
        "k", "ka", "kai", "kan", "kang", "kao", "ke", "ken", "keng", "kong",
        "kou", "ku", "kua", "kuai", "kuan", "kuang", "kui", "kun", "kuo",
        "l", "la", "lai", "lan", "lang", "lao", "le", "lei", "leng", "li",
        "lia", "lian", "liang", "liao", "lie", "lin", "ling", "liu", "long",
        "lou", "lu", "luan", "lun", "luo", "lv", "lve",
        "m", "ma", "mai", "man", "mang", "mao", "me", "mei", "men", "meng",
        "mi", "mian", "miao", "mie", "min", "ming", "miu", "mo", "mou", "mu",
        "n", "na", "nai", "nan", "nang", "nao", "ne", "nei", "nen", "neng",
        "ni", "nian", "niang", "niao", "nie", "nin", "ning", "niu", "nong",
        "nou", "nu", "nuan", "nuo", "nv", "nve",
        "o", "ou",
        "pa", "pai", "pan", "pang", "pao", "pei", "pen", "peng", "pi", "pian",
        "piao", "pie", "pin", "ping", "po", "pou", "pu",
        "qi", "qia", "qian", "qiang", "qiao", "qie", "qin", "qing", "qiong",
        "qiu", "qu", "quan", "que", "qun",
        "ran", "rang", "rao", "re", "ren", "reng", "ri", "rong", "rou", "ru",
        "ruan", "rui", "run", "ruo",
        "sa", "sai", "san", "sang", "sao", "se", "sen", "seng", "sha", "shai",
        "shan", "shang", "shao", "she", "shen", "sheng", "shi", "shou", "shu",
        "shua", "shuai", "shuan", "shuang", "shui", "shun", "shuo", "si",
        "song", "sou", "su", "suan", "sui", "sun", "suo",
        "ta", "tai", "tan", "tang", "tao", "te", "teng", "ti", "tian", "tiao",
        "tie", "ting", "tong", "tou", "tu", "tuan", "tui", "tun", "tuo",
        "wa", "wai", "wan", "wang", "wei", "wen", "weng", "wo", "wu",
        "xi", "xia", "xian", "xiang", "xiao", "xie", "xin", "xing", "xiong",
        "xiu", "xu", "xuan", "xue", "xun",
        "ya", "yan", "yang", "yao", "ye", "yi", "yin", "ying", "yong", "you",
        "yu", "yuan", "yue", "yun",
        "za", "zai", "zan", "zang", "zao", "ze", "zei", "zen", "zeng", "zha",
        "zhai", "zhan", "zhang", "zhao", "zhe", "zhen", "zheng", "zhi", "zhong",
        "zhou", "zhu", "zhua", "zhuai", "zhuan", "zhuang", "zhui", "zhun",
        "zhuo", "zi", "zong", "zou", "zu", "zuan", "zui", "zun", "zuo",
    };
}
} // namespace

int main()
{
    const auto units = buildUnits();

    // ── 6 字母音节：这三个以前因为上限=5 永远匹配不到 ──────
    {
        auto schemes = PinyinSplit::splitAll("chuang", units);
        check(!schemes.empty(), "chuang 能拆");
        check(join(schemes.front()) == "chuang", "chuang 拆成单音节", join(schemes.front()));

        check(join(PinyinSplit::splitBest("zhuang", units)) == "zhuang", "zhuang 拆成单音节");
        check(join(PinyinSplit::splitBest("shuang", units)) == "shuang", "shuang 拆成单音节");

        // 复合词里也要能认出
        check(join(PinyinSplit::splitBest("chuangshuang", units)) == "chuang|shuang",
              "chuangshuang 正确拆分", join(PinyinSplit::splitBest("chuangshuang", units)));
    }

    // ── 多种拆法都要给出 ───────────────────────────────────
    {
        auto schemes = PinyinSplit::splitAll("xian", units);
        check(schemes.size() >= 2, "xian 有多种拆法", std::to_string(schemes.size()));
        // 首个方案是长音节优先
        check(join(schemes.front()) == "xian", "xian 首选整音节", join(schemes.front()));
        bool hasSplit = false;
        for (const auto &scheme : schemes)
            if (join(scheme) == "xi|an") hasSplit = true;
        check(hasSplit, "xian 也给出 xi|an 拆法");
    }
    {
        auto schemes = PinyinSplit::splitAll("fangan", units);
        bool hasFangan = false, hasFangAn = false;
        for (const auto &scheme : schemes)
        {
            const std::string text = join(scheme);
            if (text == "fang|an") hasFangAn = true;
            if (text == "fan|gan") hasFangan = true;
        }
        check(hasFangAn, "fangan 给出 fang|an");
        check(hasFangan, "fangan 给出 fan|gan");
    }

    // ── 拆不通时的兜底 ─────────────────────────────────────
    {
        auto schemes = PinyinSplit::splitAll("qqqq", units);
        check(schemes.size() == 1, "无法拆分时只回一个方案", std::to_string(schemes.size()));
        check(join(schemes.front()) == "q|q|q|q", "退化为单字母序列", join(schemes.front()));
    }
    {
        auto schemes = PinyinSplit::splitAll("", units);
        check(schemes.empty(), "空串没有方案");
    }

    // ── 方案数量有上限，不会组合爆炸 ───────────────────────
    {
        // 全单字母串：每段都合法，拆法极多，必须被上限截住
        auto schemes = PinyinSplit::splitAll("aaaaaaaa", units, 12, 12);
        check(schemes.size() <= 12, "拆法数量受上限约束", std::to_string(schemes.size()));
    }

    // ── 误触纠错变体 ───────────────────────────────────────
    {
        // "nihaoo" 里最后一个 o 是误触（o 右边是 p），应生成 "nihaop"
        auto variants = PinyinSplit::neighborVariants("nihaoo", 24);
        check(!variants.empty(), "能生成相邻键变体");
        bool hasP = false;
        for (const auto &variant : variants)
            if (variant == "nihaop") hasP = true;
        check(hasP, "误触 o 能纠正为相邻的 p");
        // 变体长度必须与原串一致
        bool sameLength = true;
        for (const auto &variant : variants)
            if (variant.size() != 6) sameLength = false;
        check(sameLength, "变体长度不变");
        check(variants.size() <= 24, "变体数量受上限约束", std::to_string(variants.size()));
    }
    {
        // 非字母不产生变体
        auto variants = PinyinSplit::neighborVariants("123", 24);
        check(variants.empty(), "非字母不生成变体");
    }

    // ── 发音习惯类混淆 ─────────────────────────────────────
    {
        auto variants = PinyinSplit::fuzzyVariants("zhuang");
        bool hasZ = false, hasZh = false;
        for (const auto &variant : variants)
        {
            if (variant == "zuang") hasZ = true;
            if (variant == "zhuangan") hasZh = false;  // 无关项，仅确保不误伤
        }
        check(hasZ, "zh 能退化成 z");
        (void)hasZh;

        auto fangan = PinyinSplit::fuzzyVariants("fang");
        bool hasFan = false;
        for (const auto &variant : fangan)
            if (variant == "fan") hasFan = true;
        check(hasFan, "ang 能退化成 an");

        auto beginning = PinyinSplit::fuzzyVariants("zai");
        bool hasZhai = false;
        for (const auto &variant : beginning)
            if (variant == "zhai") hasZhai = true;
        check(hasZhai, "开头 z 能补全为 zh");
    }

    std::cout << (failures == 0 ? "\nALL TESTS PASSED\n" : "\nFAILED\n");
    return failures == 0 ? 0 : 1;
}
