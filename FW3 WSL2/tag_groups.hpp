#pragma once
#include <string>
#include <string_view>
#include <unordered_map>

// The source category is preserved in every export. Compound tags match
// complete words (not substrings such as "ear" in "spear").
inline std::string tagGroup(const std::string& tag,int source) {
    if(source==4)return "character";
    if(source==3)return "series";
    if(source==1)return "artist";
    if(source==5)return "meta";
    static const std::pair<std::string_view,std::string_view> rules[]={
        {"accessory","bespectacled tate_eboshi hairpods pince-nez fedora nightcap fanny_pack kanzashi qingdai_guanmao briefcase earbuds medal talisman head-mounted_display"},
        {"clothes","double-breasted unbuttoned wardrobe_malfunction wedgie partially_undressed pumps bustier okobo tengu-geta microdress silk pantylines obiage kote kneehigh furisode sleepwear pauldron waistcoat romper hagoromo overskirt skates flats spacesuit negligee"},
        {"people","interracial interspecies taur au_ra lamia harpy ancient_egyptian reverse_trap tsundere kodomo_doushi wife_and_wife people slave alternate_form harem"},
        {"pose","planted flexible frogtie plantar_flexion on_lap suspension"},
        {"adult","facial clitoris incest onee-shota fucked_silly pervert reverse_suspended_congress irrumatio assisted_exposure deepthroat flaccid spitroast defloration pokephilia you_gonna_get_raped clitoral_stimulation onee-loli public_nudity impregnation cervix urethra phimosis"},
        {"action","sheathed mind_control hypnosis unsheathed cheek-to-cheek afloat spanked spill come_hither piggyback chained caught submerged kabedon walk-in"},
        {"body","petite lesion whiskers sweaty bite_mark hairy cuts talons obliques snot pawpads beak nape scratches fewer_digits hickey"},
        {"expression","w 3: squeans hot \\m/ scowl ;q jealous :i cold humiliation"},
        {"scene","planet puddle shore shouji contrail flight_deck constellation place smokestack dusk hill"},
        {"nature","hitodama snowflake ripples crab gourd hydrangea thorn snowman clover seagull octopus embers seashell owl goldfish moss"},
        {"food","macaron parfait french_fries cream vegetable pancake baozi cupcake ramen omelet"},
        {"style","film_grain jirai_kei novel_censor novelty_censor egasumi glitch surreal graffiti collage blur_censor shikishi guro"},
        {"camera","pillarboxed lineup turnaround"},
        {"light","spotlight colorful bloom darkness"},
        {"meta","gameplay_mechanics take_your_pick ranguage beamed_eighth_notes command_spell too_many letter instant_loss alternate_universe time_paradox tally milestone_celebration profanity subtitled treble_clef emoji user_interface"},
        {"object","sakazuki explosive shotgun bolt_action scope quiver jar remote_control trident v-fin envelope rapier kunai lifebuoy bullpup cage debris stylus radio_antenna wrench lance lotion glowstick kiseru banner cosmetics megaphone stethoscope needle grenade dice uchiwa chainsaw flute map keyhole sink pill toothbrush sticker spacecraft carpet binoculars champagne_flute arch candlestand padlock digital_media_player tokkuri drumsticks ladder newspaper drone quill greatsword rug mop"},
        {"accessory","aiguillette amulet anklet anklets armband armlet ascot backpack badge bag bandaid bandana "
            "bangle barrette bead beads bell belt beret blindfold bonnet bow bowtie bracelet brooch buckle "
            "cap chain choker circlet clip collar cowbell crown crystal earclip earmuffs earphones earpiece "
            "earring earrings epaulettes eyewear flower_crown flower_wreath gauntlet gear gem gemstone "
            "glasses goggles hachimaki hair_bow hair_flower hair_ornament hair_ribbon hair_stick hair_tie "
            "hairband hairpin halo handbag hat headband headdress headgear headphones headpiece headscarf "
            "headset headwear helmet holster hood jewellery jewelry lace lanyard leash magatama mask "
            "monocle necklace necktie o-ring obijime ornament patch pendant pin pouch purse randoseru "
            "ribbon scarf scrunchie straps sunglasses tassel tasuki tiara tie umbrella visor watch "
            "wristband wristwatch"},
        {"action","adjusting aiming arms_around arms_out attack balancing bathing battle beckoning "
            "bent_over_table biting blowing brushing caressing carrying carrying_another catching chasing "
            "cheek_to_cheek clapping closing cooking covering crouching cutting dance dancing double_v "
            "draped drinking driving drowning eating elbow_rest falling fighting finger_to fingers_to "
            "fist_bump flying gesture grab grabbing grasping grip hand_in hand_on hand_to hands_on "
            "hands_together head_on headpat heart_hands hiding high_five hitting hold holding holding_hands "
            "hug hug_from_behind hugging interacting jumping kicking kiss kissing kneeling_on "
            "kneeling_on_one_knee leaning_against licking lifting looking_at_another lowering lying_on "
            "lying_on_back movement offering opening outstretched painting_(action) patting peace_sign "
            "petting picking pinky_out play playing pointing poking presenting pressing pulling punching "
            "pushing putting raising reaching reaching_out reading removing resting riding rubbing running "
            "salute saluting shooting shrugging singing sleep sleeping smashing spread squeezing standing_on "
            "stomach_lying stroking sucking swimming taking taking_a_picture talking throwing thumbs_up "
            "tied touch touching touching_self trigger_discipline tying unbuttoning undressing v wading "
            "walk walking waving wearing wielding wind_blowing wink_at_viewer wrapping writing"},
        {"adult","anal aroused bar_censor bdsm bestiality blowjob bondage bottomless bound breast_grab "
            "breast_hold bukkake butt_plug censored censoring cleft_of_venus condom cum cumdrip cunnilingus "
            "dildo doggystyle downblouse ecchi ejaculation erection erotic exhibitionism explicit fellatio "
            "femdom fetish fingering footjob foreskin gag gagged gangbang groping handjob hardcore hentai "
            "internal_cumshot lactation lewd masturbation missionary mosaic_censoring naked naked_apron "
            "nakedness netorare nsfw nude nude_cover oral orgasm orgasmic orgy paizuri panty_peek pee "
            "penetration precum public_indecency rape restrained rope_bondage sex sex_position sex_toy "
            "sexual sexually_suggestive shibari suggestive threesome topless uncensored vaginal vibrator "
            "wet_dream"},
        {"body","abs albino amputee animal_ears ankle ankles antennae anus areola areola_slip areolae arm "
            "armpit armpit_hair armpits arms ass back backboob barefoot belly belly_button bellybutton "
            "biceps blood body bodypaint bone bones breast breasts bruise bulge bust butt butt_crack "
            "cameltoe cheek cheeks chest chin claw claws cleavage collarbone crotch curvy dimples_of_venus "
            "ear ears elbows extra_limbs eyebrows face faceless facepaint facial_hair facial_mark "
            "facial_markings fang fang_out fangs fat fat_mons feet finger fingernail fingernails fingers "
            "fins flat_chest foot forehead_mark freckles fur genitalia groin hairless hand hands head hip "
            "hips horn horns injury joints knee kneepits knees leg legs leotard_cutout linea_alba lip lips "
            "lipstick long_tongue makeup markings median_furrow midriff mole mole_under_eye mouth muscle "
            "muscles muscular nail_polish nails navel neck nipple nipples nose pale paw paws pectorals "
            "penis piercing plump pointy_ears pregnant prosthesis pubic pussy ribcage ribs saliva scales "
            "scar scars sharp_teeth shoulder shoulders sideboob skin skindentation skinny snout soles "
            "stitches stomach stubble tail tailbone tails tan tanline tanlines tattoo tattoos teeth "
            "tentacle tentacles testicles thigh thigh_gap thighs toe toenail_polish toenails toes toned "
            "tongue tongue_out tooth torso underboob uterus vagina veins vulva waist wet wings wrist wrists"},
        {"camera","angle back_view bokeh centered chromatic_aberration close-up close_up closeup composition "
            "cowboy_shot cropped cropped_head cross-section depth_of_field dutch_angle extreme_close-up "
            "face_focus facing_viewer feet_out_of_frame first-person_view fisheye focus foreshortening "
            "framing from_above from_behind from_below from_side full_body head_out_of_frame headshot inset "
            "isometric letterboxed long_shot looking looking_at_viewer looking_away looking_back "
            "looking_down looking_over_shoulder looking_to_the_side looking_up lower_body motion_blur "
            "no_head out_of_frame overhead_view panorama panoramic pantyshot perspective portrait pov "
            "profile rotated selfie shot sideways silhouette straight-on symmetrical symmetry upper_body "
            "upskirt vanishing_point view viewfinder viewpoint wide_shot widescreen x-ray zoom"},
        {"clothes","activewear apron armor armwear babydoll bandages bandeau beanie bikini blazer bloomers blouse "
            "bodice bodystocking bodysuit bolero boots bra bracer breastplate bunnysuit buruma button "
            "buttons camisole cape capelet cardigan casual cheerleader cleavage_cutout cloak clothes "
            "clothes_lift clothes_removed clothing clothing_cutout coat coattails corset costume "
            "crossdressing crotchless cuffs cutoffs cutout denim dougi dress dress_shirt elbow_pads "
            "enmaided fabric fashion faulds fishnets flip-flops footwear formal frilled fundoshi fur_trim "
            "gakuran garment garter gauntlets geta glove gloves gothic_lolita greaves gym gym_shirt "
            "gym_uniform habit hakama halter halterneck hanfu haori harness heeled_boots heels highleg "
            "hip_vent hoodie jacket jeans jumpsuit kariginu kimono kneehighs lace-up lapels latex layered shrug "
            "leather legband leggings legwear leotard lingerie loafers loincloth lowleg maebari maid_apron "
            "mary_janes micro_bikini microskirt miko military minidress miniskirt mittens muffler muneate "
            "neckerchief neckwear nightgown obi off-shoulder open_fly outfit over-kneehighs overalls "
            "overcoat padding pajamas panties pants pantsu panty pantyhose partially_unbuttoned "
            "partially_unzipped pasties pauldrons pelvic_curtain petticoat pleated plugsuit pocket poncho "
            "puff puffy raincoat ribbons robe robes sailor sandal sandals santa sarashi sarong sash "
            "serafuku shawl shirt shirtlift shoe shoes shorts side_slit skirt sleeve sleeveless sleeves "
            "slippers sneakers sock socks sportswear stockings stole strap strapless suit sundress "
            "suspenders sweater sweater_dress swim swimsuit swimwear t-shirt tabard tabi tank_top "
            "thigh_strap thighband thighhigh thighhighs thighlet thighstrap thong tights top towel "
            "tracksuit trousers trunks tube_top tunic turtleneck tuxedo underbust undergarment undershirt "
            "underwear uniform unitard unzipped uwabaki v-neck vambraces veil vest yukata zettai_ryouiki "
            "zipper zouri"},
        {"expression","0_0 :/ :3 :< :> :d :o :p :q :s :t :v :x :| ;3 ;d ;o ;p >:d >_< @_@ ^-^ ^^ ^^^ ^_^ ahegao anger "
            "anger_vein angry angry_face annoyed bashful blush blushes blushing bored breath clenched "
            "closed_eyes closed_mouth confused crying crying_face d: depressed disgusted drool drooling "
            "drunk embarrassed embarrassment expression expressionless eyes_closed flustered frown frowning "
            "furrowed_brow glaring grimace grimacing grin half-closed_eyes happy heart-shaped_pupils "
            "heavy_breathing irritated jitome laugh laughing nervous nosebleed o_o one_eye_closed "
            "open_mouth parted_lips pout pouting raised_eyebrow sad sanpaku scared scream screaming "
            "seductive serious shock shocked shy sigh sleepy smile smiling smiling_face smirk smug sneer "
            "sobbing sparkle_eyes squinting stare staring surprise surprised sweat sweatdrop teardrop "
            "tearful tearing_up tears teeth_grit torogao trembling watery_eyes wide-eyed wince wink winking "
            "worried worry xd yawning"},
        {"eyes","closed_eye closed_eyes_open_eyes eye eye_contact eyeball eyebrow eyelashes eyelid eyelids "
            "eyeliner eyepatch eyes eyeshadow glowing_eyes heterochromia iris lashes no_pupils one-eyed "
            "open_eyes pupil pupils pupils_visible rainbow_eyes sclera slit_pupils tareme tears_in_eyes "
            "tsurime"},
        {"food","alcohol apple banana beer berry bowl bread burger cake can candy carrot cheese cherry "
            "chocolate chopsticks coffee cookie corn cup dango dessert doughnut drink fish_bowl fish_cake "
            "food fork fruit grapes ice_cream juice lollipop meat milk mochi mug noodles onigiri orange "
            "peach pepper pizza plate pocky popsicle potato pumpkin rice sake sandwich slice soda soup "
            "spoon strawberry sushi tea teacup teapot tomato udon vegetables wagashi watermelon wine"},
        {"hair","afro ahoge bald bangs beard blunt_ends bob bob_cut braid braided braids bun cowlick curls "
            "drill_hair floating_hair forehead fringe goatee hair hair_between_eyes hair_over_eyes "
            "hair_over_one_eye hairbun hairclip haircut hairdo hairline hairstyle half_updo hime_cut mohawk "
            "moustache mullet mustache one_side_up parted_bangs pigtail pigtails ponytail ponytails "
            "ringlets side_ponytail sideburns sidelock sidelocks streaked_hair topknot twin_drills "
            "twintails two_side_up undercut updo"},
        {"light","afterimage aura backlight backlighting beam black_and_white bright bronze color colors colour "
            "contrast dark electricity energy explosion fire glare glint glow glowing gold gradient "
            "grayscale greyscale high_contrast highlights hue illuminated lens_flare light lighting lights "
            "low_contrast magic moonlight multicolored neon palette reflection reflections saturation sepia "
            "shade shading shadow shadows silhouette_only silver sparkle sunbeam sunlight theme trail "
            "transparent"},
        {"meta","2koma 3koma absurdres alternate_version anniversary artist artist_logo artist_name "
            "artist_request bad_anatomy bad_id barcode blurry blush_lines bubble caption challenge "
            "character_name character_request chinese collaboration comic_panel commentary "
            "commentary_request commission connection copyright copyright_name copyright_request cover "
            "credits crossover date dated dialogue eighth_note english english_text error exclamation_mark "
            "font highres japanese jpeg_artifacts korean language lines logo lowres meta motion_lines "
            "multiple_views music name name_tag number official_art original page photo_background phrase "
            "picture_frame pun quality question_mark reference_sheet request resized resolution revision "
            "sample scan screenshot signature sound_effects source source_request speech speech_bubble "
            "spoken spoken_heart subtitle subtitles symbol tag tagme text text_focus textless thank_you "
            "thumbnail translated translation translation_request untranslated username watermark "
            "web_address word words zzz"},
        {"nature","animal animals antlers bamboo bat bear beetle bird birds blossom bouquet branches bug bunny "
            "bush butterfly canid canine cat cherry_blossoms chick chicken cow creature crow deer dinosaur "
            "dog dolphin dove dragon duck eagle egg elephant feathers feline fish flower fox frog goat hawk "
            "hibiscus horse insect insects jellyfish kitty leaf leaves lily lion lizard lotus monkey mouse "
            "mushroom panda penguin petals pig plant pokemon pokemon_(creature) rabbit raccoon rat rose "
            "roses shark sheep snake spider starfish sunflower tail_feathers tiger tulip turtle unicorn "
            "vine vines whale wing wolf"},
        {"object","aircraft airplane ammunition anchor arrow axe ball balloon basket basketball bass baton "
            "beachball bicycle bike blade blanket board boat bomb book bookbag books bottle bow_and_arrow "
            "box broom bucket bullet bus cable camera candle cane cannon car card cards cellphone "
            "chalkboard chess_piece cigarette clipboard clock club coin computer confetti console container "
            "controller cord cushion dagger doll door drum fan feather flask game_console game_controller "
            "gaming gift glass gohei guitar gun h&k hammer handcuffs handgun heart_pillow honda hose "
            "innertube instrument jack-o'-lantern jet katana key keyboard keys knife ladle lamp lamppost "
            "lantern laptop launcher lightbulb lightstick lock machine machine_gun machinery mazda mecha "
            "metal microphone mirror money monitor motorcycle nintendo nintendo_switch notebook object "
            "ofuda orb pages paintbrush paper parasol pen phone photo_frame piano pillow pipe pistol plane "
            "playstation plushie pole polearm revolver rifle ring robot rocket rope sack saucer saw "
            "scabbard scissors screen scroll scythe shackles sheath shell shield shimenawa ship shovel sign "
            "smartphone soap speaker spear staff statue stick stool suitcase switch sword syringe table "
            "tablet_pc tank tape television tennis test_tube tool torch torpedo toy train tray truck tube "
            "vase vehicle violin walther wand watercraft weapon weapon_on_back weaponry weapons wheel whip "
            "whistle"},
        {"pattern","argyle border camouflage checkered checks circle crescent cross design designs diamond dots "
            "emblem flag floral frills gold_trim heart heart-shaped hearts motif music_note musical_note "
            "paint pattern patterns pentagram plaid polka polka_dot print rainbow sakura shape skull "
            "sparkling spikes square squares squiggle squiggles star stars stripe striped stripes "
            "text_print triangle trim yin_yang"},
        {"people","1other adult age_difference age_progression aged_down aged_up alien ambiguous_gender "
            "androgynous android angel animal_personification animalization baby bara bishounen boy boys "
            "bride brother_and_sister brothers cat_boy cat_girl character characterization child clone "
            "cosplay couple cousins crowd cyborg dancer daughter demon dragon_girl draph elderly elf erune "
            "everyone fairy family father female female_focus female_protagonist friends furry futanari "
            "genderless genderswap ghost giant giantess girl girls god group gyaru height_difference hetero "
            "human humanization husband husband_and_wife idol jiangshi kaiju kemonomimi king kitsune knight "
            "kogal kyuubi living_object loli lovers magician maid male male_focus man manly mascot mature "
            "mature_female mature_male mermaid minigirl miqo'te monster monster_boy monster_girl mother "
            "multiple multiple_boys multiple_girls multiple_others nekomata ninja no_humans nun nurse "
            "officer old oni otoko_no_ko parents person persona personification pet pirate police "
            "policewoman priestess prince princess prostitute queen royal shota sibling siblings sisters "
            "size_difference skeleton soldier solo solo_focus son succubus superhero teacher tomboy "
            "transformation triplets twins vampire vtuber waitress witch wizard woman yandere yaoi youtuber "
            "yuri zombie"},
        {"pose","all_fours arched arched_back arching arm_behind_head arm_support arm_up arms_at_sides "
            "arms_behind_back arms_behind_head arms_crossed arms_spread arms_up back-to-back back_arch "
            "backbend bending bent bent_over bowing contrapposto crawling crossed crossed_ankles "
            "crossed_arms crossed_fingers crossed_legs crouch curled curled_up dogeza face-to-face "
            "feet_together fetal fetal_position floating folded hand_up hands_on_hips hands_up handstand "
            "hanging head_tilt hugging_own_legs indian_style knee_up kneeing kneel kneeling knees_up "
            "leaning leaning_back leaning_forward leaning_on leaning_on_person leg_lift leg_up legs_apart "
            "legs_crossed legs_over_head legs_together legs_up lotus_position lying lying_down "
            "lying_on_side midair on_all_fours on_back on_knees on_side on_stomach outstretched_arms "
            "outstretched_hand pigeon-toed pose poses reclining sandwiched seiza side-by-side sitting "
            "sitting_down sitting_on sitting_on_lap slouching split splits spread_arms spread_eagle "
            "spread_legs squat squatting stance stand standing standing_on_head standing_on_one_leg "
            "standing_split straddle straddling stretched_out tiptoes top-down_bottom-up twisted_torso "
            "upside-down wariza yoga yokozuwari"},
        {"scene","aerial_fireworks airport apartment architecture archway armchair autumn background balcony "
            "bath bathroom bathtub beach bed bedroom bench birthday bookshelf branch bridge building "
            "buildings cafe castle chair chair_sofa christmas christmas_tree city cityscape classroom cliff "
            "cloud clouds cloudy corridor couch countryside curtains day desert desk doorway evening fence "
            "festival field fireplace fireworks flames floor flower_field flowers fog forest furniture "
            "futon garden grass ground halloween hallway home horizon hospital house ice indoor indoors "
            "interior jail kitchen kotatsu lake landscape library locker moon morning mountain mountains "
            "nature new_year night night_sky ocean ocean_floor office onsen outdoors park "
            "partially_submerged pillar pool poolside rain raining rainy restaurant river road rock rocks "
            "rooftop room ruins sand scenery school school_festival schoolroom sea season shelf shop shower "
            "shrine sky skyline skyscraper smoke snow snowing snowy space sparkles spring stadium stage "
            "stairs starry steam street summer sun sunrise sunset tatami temple throne tiles toilet torii "
            "tower train_station tree trees twilight underwater valentine wall water water_drop wainscoting ceiling "
            "water_surface waterfall waves weather wind window window_frame winter"},
        {"style","2d 3d 3d_render 4koma abstract alternate_costume animated anime animification art artbook "
            "artstyle brush cartoon cel_shading character_sheet chibi colored colorized comic comic_book "
            "contemporary cyberpunk dark_fantasy doujinshi drawing fantasy flat_color game game_cg gothic "
            "halftone horror illustration ink lineart linework manga meme monochrome monochrome_drawing "
            "oekaki oil oil_painting outline painting panel parody pastel pastel_(medium) pencil "
            "pencil_(medium) photo photograph photorealism photorealistic photoshop_(medium) pixel "
            "pixel_art pixelated realism realistic reference render retro rough science_fiction screentones "
            "shaded sketch sketchbook sprite still_life style tachi-e texture thick_outline traditional "
            "traditional_media unfinished uniform_design unofficial watercolor watercolor_(medium) "
            "watercolor_painting"},
    };
    static const auto map=[]{
        std::unordered_map<std::string_view,std::string_view> m;
        for(auto [key,list]:rules)while(!list.empty()){
            auto pos=list.find(' ');
            m.emplace(list.substr(0,pos),key);
            if(pos==list.npos)break;
            list.remove_prefix(pos+1);
        }
        return m;
    }();
    auto lookup=[](std::string_view w)->std::string {
        auto it=map.find(w);return it==map.end()?std::string():std::string(it->second);
    };
    if(auto kind=lookup(tag);!kind.empty())return kind;
    // An -ing ending alone is not evidence of an action (e.g. wainscoting).
    // Prefer the explicit vocabulary and reviewed compound tags.
    auto s=std::string_view(tag);
    if(s.size()==4 && s.find_first_not_of("0123456789")==s.npos)return "meta";
    if(s.ends_with("_(constellation)")||s.ends_with("_(planet)"))return "scene";
    if(s.ends_with("_(phrase)")||s.ends_with("_(company)")||s.ends_with("_(brand)")||s.ends_with("_connection"))return "meta";
    if(s.ends_with("_(style)"))return "style";
    if(s.ends_with("_(meme)"))return "style";
    if(s.starts_with("looking_"))return "camera";
    if(s.ends_with("_position") || s.ends_with("_pose"))return "pose";
    if(s.starts_with("standing_")||s.starts_with("sitting_")||s.starts_with("lying_")||s.starts_with("kneeling_")||s.starts_with("leaning_"))return "pose";
    if(s.starts_with("hand_")||s.starts_with("hands_")||s.starts_with("arms_")||s.starts_with("finger_"))return "action";
    if(s.ends_with("_background"))return "scene";
    if(s.ends_with("_print"))return "pattern";
    if(s.ends_with("_lift")||s.ends_with("_pull"))return "action";
    if(s.find_first_not_of("0123456789+")!=0){
        auto tail=s.substr(std::min(s.size(),s.find_first_not_of("0123456789+")));
        if(tail.starts_with("girl")||tail.starts_with("boy")||tail.starts_with("other"))return "people";
    }
    if(s.ends_with("_(medium)")||s.ends_with("_(artist)"))return "style";
    if(s.ends_with("_request")||s.starts_with("spoken_")||s.ends_with("_text"))return "meta";
    if(s.ends_with("_trim")||s.ends_with("_pattern"))return "pattern";
    if(s.ends_with("_focus"))return "camera";
    if(s.find_first_of("abcdefghijklmnopqrstuvwxyz0123456789")==s.npos)return "expression";
    auto first=lookup(s.substr(0,s.find('_')));
    if(first=="action")return first;
    if(s.ends_with("_hair"))return "hair";
    if(s.ends_with("_eyes"))return "eyes";
    if(first=="pose")return first;
    while(!s.empty()){
        auto pos=s.rfind('_');
        auto word=s.substr(pos+1);
        if(word.size()>2 && word.front()=='(' && word.back()==')')word=word.substr(1,word.size()-2);
        if(auto key=lookup(word);!key.empty())return key;
        if(word.size()>3 && word.ends_with("s"))if(auto k=lookup(word.substr(0,word.size()-1));!k.empty())return k;
        if(pos==s.npos)break;
        s=s.substr(0,pos);
    }
    return "other";
}
