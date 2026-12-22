#pragma once
#include "tag_groups.hpp"
#include <set>
#include <vector>

// Only use parenthetical qualifiers that actually identify works in the dictionary.
inline std::string workOf(const std::string& tag,const std::set<std::string>& works) {
    auto p=tag.rfind("_(");
    if(p==tag.npos || !tag.ends_with(')'))return {};
    auto name=tag.substr(p+2,tag.size()-p-3);
    return works.contains(name)?name:std::string{};
}
inline bool containsAny(std::string_view text,std::string_view words){
    while(!words.empty()){
        auto p=words.find(' ');
        if(text.find(words.substr(0,p))!=text.npos)return true;
        if(p==words.npos)break;
        words.remove_prefix(p+1);
    }
    return false;
}
inline std::string classifyTag(const std::string& tag,int source,const std::string& alias,const std::string& work){
    if(source==0 && !work.empty())return "series";
    auto base=tagGroup(tag,source);
    if(source!=0)return base;
    if(tag=="hikimayu" || tag.find("eyebrow")!=tag.npos || tag=="mascara")return "eyes";
    if(tag=="yoga_pants"||tag=="chemise"||tag=="tailcoat"||tag=="single_pantsleg")return "clothes";
    if(tag=="yoga_mat")return "object";
    if(tag=="floating_card")return "object";
    if(tag=="lemon")return "food";
    if(tag=="folded_ponytail" || tag=="crossed_bangs")return "hair";
    if(base!="other")return base;
    if(tag=="tombstone"||tag=="surfboard"||tag=="puppet"||tag=="walkie-talkie"||tag=="spatula")return "object";
    if(tag=="tricorne"||tag=="diadem"||tag=="helm")return "accessory";
    if(tag=="church"||tag=="path")return "scene";
    if(tag=="bento")return "food";
    if(tag=="tribadism"||tag=="prostitution"||tag=="surrounded_by_penises")return "adult";
    if(tag=="roman_numeral"||tag=="typo")return "meta";
    static constexpr std::pair<std::string_view,std::string_view> hints[]={
        {"eyes","眉 まゆ 毛睫 睫 まつげ 眼球 瞳 目つき アイシャドウ 눈썹 속눈썹 눈동자"},
        {"hair","髪 髮 发型 ヘア 前髪 ツインテール 머리카락 헤어스타일"},
        {"accessory","眼鏡 眼镜 帽子 ネックレス リボン カチューシャ ピアス 髪飾り 안경 모자 목걸이"},
        {"clothes","パンツ ドレス 上着 制服 服装 着物 衣装 シャツ スカート 水着 靴下 下着 服饰 衣服 裙 靴 치마 의상 원피스 수영복"},
        {"pose","座り 座る 立ち姿 ポーズ 跪 姿勢 寝そべ 앉기 포즈 자세"},
        {"action","握手 抱き 踊り 走る 掴む 持つ 蹴り ジャンプ ダンス 춤추"},
        {"expression","微笑 笑顔 泣き 怒り 涙 表情 泣く 照れ 笑う 미소 표정"},
        {"camera","構図 俯瞰 煽り 視点 見上げ 구도 시점"},
        {"style","画風 厚塗り 絵柄 水彩 ドット絵 スケッチ イラスト風 화풍 수채화"},
        {"scene","背景 室内 屋外 風景 海辺 街並み 배경 실내"},
        {"light","色彩 光源 逆光 発光 影絵 조명 역광"},
        {"nature","動物 生物 妖怪 植物 鳥類 花びら 昆虫 동물 식물"},
        {"food","料理 食べ物 果物 レモン 野菜 フルーツ お菓子 ケーキ 飲み物 음식 과일"},
        {"object","武器 道具 楽器 機械 銃 剣 乗り物 家具 自動車 무기 장비 도구"},
        {"body","尻尾 しっぽ 角っ娘 筋肉 素肌 耳付き 足裏 腹筋 体型 꼬리 근육 체형"},
        {"adult","露出 全裸 裸体 性交 性器 射精 야외노출"},
        {"pattern","模様 柄物 縞々 水玉 무늬"},
        {"people","擬人化 人外 妖精 兄弟 姉妹 双子 쌍둥이 자매"},
        {"meta","文字 セリフ 台詞 吹き出し ロゴ 대사 글자"}
    };
    for(auto [parent,h]:hints)if(containsAny(alias,h))return std::string(parent);
    return base;
}
inline std::string subGroup(const std::string& tag,const std::string& parent,const std::string& alias,const std::string& work){
    if(parent=="series")return work.empty()?"작품명":"작품 관련";
    if(parent=="character")return work.empty()?"캐릭터명":"작품별 캐릭터";
    if(parent=="clothes" && (tag=="shrug_(clothing)" || tag.ends_with("_shrug")))return "겉옷";
    if(parent=="scene" && tag.ends_with("_background"))return "배경";
    if(parent=="object" && (tag=="card" || tag.ends_with("_card")))return "도구·물건";
    if((parent=="eyes" && tag.ends_with("_eyes")) || (parent=="hair" && tag.ends_with("_hair"))){
        auto stem=std::string_view(tag).substr(0,tag.size()-5);
        auto last=stem.substr(stem.rfind('_')+1);
        static constexpr std::string_view colors[]={
            "black","white","grey","gray","silver","gold","golden","red","orange","yellow","brown","blonde","blond",
            "auburn","green","blue","pink","purple","aqua","teal","violet","cyan","magenta","lavender","crimson",
            "turquoise","amber","hazel","rainbow","gradient","multicolored","two-tone","split-color","colored","streaked"
        };
        for(auto color:colors)if(last==color)return parent=="eyes"?"눈 색상":"색상";
    }
    if(parent=="eyes" && !tag.ends_with("_eyes") && containsAny(alias,"眉 まゆ 눈썹"))return "눈썹";
    // First matching rule within the parent wins.
    using Rule=std::pair<std::string_view,std::string_view>;
    static const std::unordered_map<std::string,std::vector<Rule>> rules={
        {"pose",{
            {"앉기·무릎","sitting squatting kneel seiza wariza yokozuwari indian_style"},
            {"서기·균형","standing tiptoe contrapposto"},
            {"눕기·엎드리기","lying on_back on_side on_stomach all_fours prone supine"},
            {"팔·손 위치","arm hand elbow wrist"},
            {"다리·발 위치","leg knee feet foot thigh ankle"},
            {"몸통·방향","lean arch bend bent tilt twist upside"},
            {"복합 자세",""}
        }},
        {"action",{
            {"손동작","finger hand gesture pointing sign fist thumb"},
            {"잡기·들기","hold carry grab grasp grip wield"},
            {"옷·소품 조작","pull lift remov adjust unbutton undress zip"},
            {"교류·접촉","hug kiss touch pat lick caress"},
            {"운동·이동","run jump walk fly ride swim dance kick fight"},
            {"행동·상태",""}
        }},
        {"eyes",{
            {"눈썹","eyebrow hikimayu"},
            {"속눈썹·화장","lash mascara makeup eyeliner eyeshadow"},
            {"동공·홍채","pupil iris"},
            {"눈 색상","heterochromia eye_color"},
            {"눈 모양·상태",""}
        }},
        {"hair",{
            {"앞머리","bangs fringe"},
            {"길이","long short medium"},
            {"묶음·땋기","ponytail twintail braid bun tied"},
            {"색상","hair_color multicolor streak highlight"},
            {"머리 모양",""}
        }},
        {"clothes",{
            {"속옷·수영복","underwear panties bra_ _bra lingerie swimsuit bikini leotard thong boxer"},
            {"양말·신발","sock footwear shoe boot sandal heel pantyhose thighhigh stocking kneehigh tights sneaker"},
            {"원피스·치마","dress skirt gown"},
            {"하의","pants shorts jeans trousers hakama"},
            {"겉옷","jacket coat cape blazer cardigan cloak shrug"},
            {"상의","shirt sweater blouse hoodie top vest"},
            {"제복·전통복","uniform kimono yukata maid suit armor school miko military"},
            {"디테일·착용법","sleeve collar cutout open torn off_ strap"},
            {"의복·세트",""}
        }},
        {"accessory",{
            {"머리 장식","hair ribbon head bow hat crown cap veil bonnet"},
            {"안경·얼굴 장식","glass mask monocle visor blindfold"},
            {"목 장식","necklace collar scarf neck choker tie"},
            {"보석·장신구","earring ring jewel bracelet pendant brooch anklet"},
            {"가방·허리","bag belt pouch backpack"},
            {"기타 소품",""}
        }},
        {"body",{
            {"얼굴·피부","face cheek skin lips mouth tongue nose chin teeth freckle mole"},
            {"손·발","hand finger leg foot feet toe nail arm thigh"},
            {"체형·근육","muscle abs fat slim tall petite build"},
            {"동물·판타지 특징","tail horn wing fang animal ears scale claw fur"},
            {"몸통·가슴","breast chest waist navel belly stomach hip back nipple"},
            {"신체 특징",""}
        }},
        {"expression",{
            {"미소·기쁨","smile happy laugh grin joy"},
            {"슬픔·눈물","cry tear sad frown"},
            {"분노·불쾌","angry anger annoyed scowl pout"},
            {"당황·수줍음","blush shy embarrass surprise sweat nervous"},
            {"눈·입 표정","wink mouth tongue eyes lips"},
            {"감정·기호",""}
        }},
        {"people",{
            {"인원·구성","girl boy other solo multiple parent crowd"},
            {"관계·가족","sister brother parent daughter family friend couple wife husband twins"},
            {"종족·속성","elf demon angel vampire cat monster fairy dragon"},
            {"역할·인물",""}
        }},
        {"camera",{
            {"시선","looking gaze eye_contact"},
            {"방향·시점","from_ view angle profile perspective pov"},
            {"프레이밍","shot close-up focus crop full_body upper_body lower_body"},
            {"구도",""}
        }},
        {"scene",{
            {"하늘·날씨","sky sun moon star rain snow cloud night sunset"},
            {"실내","room indoors kitchen house school bed bath ceiling wainscoting"},
            {"도시·건축","city building street road bridge town window"},
            {"자연 풍경","ocean sea beach mountain forest field lake water river"},
            {"배경","background"},
            {"공간·장소",""}
        }},
        {"light",{
            {"색상·채도","color monochrome sepia gradient palette"},
            {"빛·광원","light glow sun neon"},
            {"그림자·반사","shadow reflection shade"},
            {"시각 효과",""}
        }},
        {"nature",{
            {"꽃·식물","flower rose leaf leaves tree plant blossom petal grass lily"},
            {"조류·곤충","bird butterfly moth insect bee crow"},
            {"동물","cat dog bunny rabbit horse fox wolf fish snake animal"},
            {"자연물·생물",""}
        }},
        {"food",{
            {"음료·주류","drink tea coffee milk juice beer wine bottle soda"},
            {"디저트","cake candy chocolate ice_cream cream cookie sweet"},
            {"과일·채소","fruit apple strawberry lemon cherry banana vegetable peach"},
            {"요리·식재료",""}
        }},
        {"pattern",{
            {"무늬","stripe plaid dot floral check print pattern"},
            {"재질","lace silk leather metal latex fabric"},
            {"도형·상징",""}
        }},
        {"object",{
            {"무기·방어구","weapon sword gun rifle bow knife shield spear blade pistol armor"},
            {"전자기기","phone computer monitor camera screen headphone tv"},
            {"교통수단","car train vehicle bike aircraft ship plane"},
            {"악기","guitar instrument piano violin"},
            {"가구·생활용품","chair bed desk table mirror pillow blanket"},
            {"도구·물건",""}
        }},
        {"style",{
            {"매체·기법","medium painting sketch watercolor pencil ink lineart pixel art_ drawing"},
            {"색채·효과","monochrome greyscale blur grain filter"},
            {"양식·표현",""}
        }},
        {"adult",{
            {"노출·의상","nude naked topless bottomless exposure undress clothing see-through panty"},
            {"신체 부위","penis vagina anus genital testicle clitoris"},
            {"행위·상황",""}
        }},
        {"meta",{
            {"문자·대사","text speech letter language name sound subtitle"},
            {"서명·표식","signature watermark logo copyright username"},
            {"작품 형식","comic panel page cover parody crossover"},
            {"기록·기타",""}
        }},
        {"other",{
            {"상태·변화","dirty broken damage crack growth torn defeat"},
            {"미분류",""}
        }},
    };
    auto it=rules.find(parent);
    if(it!=rules.end())for(auto [label,keys]:it->second)
        if(keys.empty()||containsAny(tag,keys))return std::string(label);
    return "기타";
}
