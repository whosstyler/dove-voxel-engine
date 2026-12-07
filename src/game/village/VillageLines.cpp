#include "game/village/VillageLines.h"

namespace village
{
namespace
{
template <size_t N> const char* PickFrom(const char* const (&arr)[N], uint32_t h) { return arr[h % N]; }

// ---- greetings: [personality][time slot][3] ----
const char* const kGreet[6][4][3] = {
    // Cheerful
    {{"Good morning, sunshine! Isn't {village} just sparkly today?", "Morning! I already said hi to every flower on the way here!",
      "Oh, hello hello! The best days start with a friendly face!"},
     {"Afternoon, friend! I've been humming the same song all day!", "Hiya! Want to hear what made me laugh at lunch? ...I forgot. Still laughing!",
      "There you are! {village} feels brighter when you visit!"},
     {"Good evening! The sky's going all peachy - my favourite colour!", "Evening! Let's watch the lamps flick on together sometime!",
      "Ooh, hello! Evenings in {village} are like a warm blanket, right?"},
     {"Psst - hi! I couldn't sleep, so I'm counting fireflies.", "Oh! A night owl like me! Hehe, don't tell the Mayor.",
      "Hello, moonlight buddy! Everything's so quiet and cosy."}},
    // Grumpy
    {{"Hmph. Morning. Too early for chit-chat.", "You again. ...Good morning, I suppose.",
      "The rooster woke me. The rooster is on my list."},
     {"What? Oh, it's you. Fine. Afternoon.", "I was busy grumbling. Now I'm busy talking to you. Happy?",
      "Afternoon. Don't step on the flowerbeds. ...They're not mine. I just like them."},
     {"Evening. Finally, some peace and quiet. Mostly.", "The day's nearly done. Best part of it, if you ask me.",
      "Hmph. Evening. Did you eat properly today? ...Just asking."},
     {"It's the middle of the night. Why are we both awake?", "Go home and sleep. ...After you tell me why you're out.",
      "Shh. Night's the only time {village} is quiet. Don't ruin it."}},
    // Shy
    {{"Oh! G-good morning... I didn't see you there.", "Um... morning. I made extra tea, if you... never mind.",
      "H-hello! Sorry, I'm still waking up..."},
     {"Oh... hi. It's nice that you stopped by. Really.", "Um, good afternoon... I like your... um... everything!",
      "Ah! Hello... I was just practising saying hello. Hello!"},
     {"G-good evening... the lamps make everything feel safe, don't they?", "Oh, evening... I like this time. Fewer people. Except you. That's fine!",
      "Um... hi. The sunset was pretty. I wanted to tell someone."},
     {"Eep! Oh, it's you. Phew... good night... I mean, hello.", "I-I couldn't sleep... the crickets are so loud...",
      "Oh... you're up late too? That's... kind of nice."}},
    // Dreamy
    {{"Mm...? Oh, morning. I dreamt I was a cloud. It was fluffy.", "The dew looks like tiny stars that forgot to go home...",
      "Morning... or is it? Time is a soft sort of thing."},
     {"Hello... did you see that cloud? It looked exactly like a teapot.", "Mm, afternoon. I was listening to the wind. It hums, you know.",
      "Oh, hi. I lost my thought. If you find it, it's the shiny one."},
     {"The sky is blushing... I think it likes us.", "Evening... the first star is out. I named it after you.",
      "Mm... the light is all golden and slow. Like honey."},
     {"Shh... the stars are whispering. Can you hear them?", "The moon is extra round tonight. I think it ate well.",
      "Oh... hello, fellow dreamer. Isn't the night lovely?"}},
    // Sporty
    {{"Morning! I've already done three laps of {village}! You?", "Rise and shine! Muscles don't stretch themselves!",
      "Yo! Perfect morning for a jog, right? Right!"},
     {"Hey hey! Midday power snack time - gotta keep the energy up!", "Afternoon! Bet I can beat you to the well. ...Next time!",
      "Yo! You look strong today. Been chopping trees?"},
     {"Evening! Cooldown stretches - very important. Join me!", "Hey! Long day? Shake it out! Like this! Wiggle!",
      "Evening, champ! Rest is part of training too, you know."},
     {"Late-night stroll? Respect. Good cardio.", "Yo... I'm supposed to be asleep. Recovery is key...",
      "Night training! Just kidding. I was getting a midnight snack."}},
    // Scholarly
    {{"Good morning. Did you know the dew point today is ideal for mushrooms?", "Ah, morning. I've been reading since dawn. Riveting stuff.",
      "Good morning! The early mind catches the... knowledge."},
     {"Good afternoon. I was cataloguing beetles. Nine new legs today!", "Ah, hello. Fun fact: {village} was built around its well for a reason.",
      "Afternoon. Please, stay a moment - I need a break from footnotes."},
     {"Good evening. The sunset's colours are just light scattering, yet... lovely.", "Evening. Time to light a candle and read until my eyes complain.",
      "Ah, good evening. Did you know owls can't move their eyes? Neither can I, after all this reading."},
     {"Burning the midnight oil as well? I respect that.", "The constellations are very clear tonight. Look - the Great Teapot.",
      "Good... evening? Morning? I lost track. Books do that."}}};

const char* const kWeather[7][3] = {
    {"The sun's out in {village}! Perfect day for doing nothing at all.", "Clear skies today. Even the bees look cheerful.",
     "Not a cloud in sight - the laundry will dry in no time!"},
    {"The rain makes the flowers so happy. I can almost hear them slurping.", "Pitter, patter... I love the smell of rain on warm stones.",
     "Rain again! Puddle-jumping is a perfectly grown-up hobby."},
    {"Did you hear that thunder?! Stay close to a roof, okay?", "Storms make me want to bundle up with soup and a book.",
     "The lightning lit up the whole plaza! Spooky but kind of beautiful."},
    {"Snow! Everything looks like it's wearing a cosy blanket.", "My nose is cold but my heart is warm. Snow days are the best!",
     "Want to build a snow-villager later? I call making the hat!"},
    {"This fog is so thick, I said hello to a lamppost earlier.", "Foggy days feel like the world's taking a nap.",
     "The fog makes {village} feel like a secret. Shh."},
    {"Sand everywhere! In my boots, my hair, my sandwich...", "Keep your scarf over your nose - this sandstorm means business!",
     "The dunes are restless today. Best stay near the houses."},
    {"Cloudy today... the sky's thinking about something.", "Grey skies, but cosy ones. Good tea weather.",
     "The clouds are so puffy, I want to poke them."}};

const char* const kSeason[4][4] = {
    {"Spring in {village}! Everything smells like new leaves.", "The blossoms are out! I keep finding petals in my pockets.",
     "Spring rain, spring flowers, spring cleaning... okay, maybe not that last one.", "Baby birds are hatching everywhere. So much tiny chirping!"},
    {"Summer! Long days and warm nights - perfect for stargazing.", "It's so warm! I'd swim in the well if the Mayor let me.",
     "Summer fruit is the best fruit. That's just science.", "The crickets sing all night in summer. Free concerts!"},
    {"Autumn leaves crunch so nicely underfoot. Crunch, crunch!", "Mushroom season! The forest smells earthy and wonderful.",
     "Autumn means pie. And sweaters. And pie in sweaters.", "The trees are all red and gold. Like they're dressed up for a party."},
    {"Winter's here. Time for thick socks and thicker soup.", "The nights are long in winter. More time for stories!",
     "My breath makes little clouds. I pretend I'm a dragon.", "Everything's so quiet under the snow. Peaceful, isn't it?"}};

// ---- friendship tiers: [personality][tier 0..3][2] ----
const char* const kTier[6][4][2] = {
    {{"I'm so glad you moved here! We're going to be great friends, I can tell!", "Have you met everyone in {village} yet? They're all lovely!"},
     {"You know, you make my day a little brighter every time.", "I saved you the best spot on the bench. It's the one with the view!"},
     {"I told everyone you're my favourite neighbour. Is that okay? Too late!", "When you're not around, I keep a list of things to tell you."},
     {"Best friends forever? Best friends forever. It's decided!", "Whatever happens, you'll always have a friend in {village}. Me!"}},
    {{"Hmph. Newcomer. We'll see if you stick around.", "Don't expect me to be all sunshine and rainbows."},
     {"You're... not as annoying as I thought. Don't let it go to your head.", "I fixed the squeaky gate on your path. It was bothering ME. That's all."},
     {"I don't say this often. Or ever. But... I'm glad you're here.", "If anyone gives you trouble, you send them to me."},
     {"You're the only one I'd share my good tea with. Remember that.", "...Thanks. For being a friend. Now go, before I get sappy."}},
    {{"Um... you're new, right? I-I'm not very good with new people...", "S-sorry, I get nervous. It's not you. It's... everyone."},
     {"I don't feel so nervous around you anymore. That's... new.", "I pressed a flower for you. It's in my book. You can see it... someday."},
     {"You're one of the few people I can just... talk to. Thank you.", "I wrote a poem. About {village}. You're in it. A little."},
     {"I feel brave when you're around. Isn't that funny?", "You're my best friend. I practised saying that. It came out right!"}},
    {{"You have a curious aura. Kind of... minty? I like it.", "Hello, new person. Do you dream in colour?"},
     {"I dreamt about you last night. You were a very kind teapot.", "The stars said you'd be a good friend. They're rarely wrong."},
     {"When I look at the clouds now, I find shapes that remind me of you.", "You make the real world almost as nice as dreams."},
     {"Even my dreams are better since we became friends.", "If I ever float away, you're the one I'd want holding the string."}},
    {{"New in town? Cool! Want to race sometime?", "You've got good legs for climbing. I can tell these things."},
     {"Training's more fun with a buddy! Let's work out sometime!", "You're getting stronger! I can see it in how you carry stuff!"},
     {"You're my training partner for life now. No take-backs!", "I told the blacksmith you could probably lift an anvil. Don't prove me wrong."},
     {"Team us! Unbeatable! Unstoppable! Undefeated at hugs!", "Whatever the challenge, I'd want you on my team."}},
    {{"A new resident! I'll need to update my census. Name, hobbies...?", "Welcome. {village} has an interesting history, if you ever want to hear it."},
     {"You ask good questions. That's rarer than you'd think.", "I've started a file on you. Purely academic! Mostly."},
     {"Talking with you is the highlight of my research day.", "I named a moss species after you. It's very resilient."},
     {"Of all my discoveries, our friendship might be the finest.", "I've concluded, after careful study, that you're my best friend."}}};

const char* const kRole[][4] = {
    {"mayor", "Welcome to {village}! As Mayor, I promise our town is the cosiest around.",
     "Check the task board by the well - neighbours always need a hand!", "Running a town is mostly smiling and fixing fences. I love it."},
    {"shop:general", "Need seeds, snacks or string? My shop has a bit of everything!",
     "I restock every morning. The early shopper gets the best apples!", "If you can't find it on my shelves, it probably doesn't exist. Probably."},
    {"shop:blacksmith", "The forge has been roaring all day. Bring me ore and I'll make it sing.",
     "Copper, iron, gold - each one rings differently under the hammer.", "Dull tools make dull days. Let me sharpen that pickaxe sometime."},
    {"shop:tailor", "Every stitch tells a story. Mine are mostly about cats.",
     "I'm designing a new hat. It's either a masterpiece or a tea cosy.", "Fabric is like a hug you can wear!"},
    {"shop:fishmonger", "Fresh catch today! Well, fresh-ish. Okay, it's from this morning.",
     "The fish bite best at dawn and dusk. That's my secret. Don't tell.", "Smell that? That's the smell of an honest day's fishing."},
    {"shop:cafe", "Fresh pastries are out of the oven! The whole plaza smells like butter.",
     "A warm drink fixes most things. The rest need two warm drinks.", "Come by the cafe sometime - I'll draw a heart in your foam."},
    {"museum", "The museum has room for every fossil, fish and bug you can find.",
     "Every donation tells us a little more about our world. Thrilling!", "Please don't touch the exhibits. Unless you're donating more."},
    {"villager", "I don't have a shop, but I do have lots of opinions about flowers.",
     "I spend my days wandering {village}. Someone has to admire it properly!", "My job is being a good neighbour. I'm very good at it."}};
const char* const kSunday[] = {"It's Sunday! Shops are closed, hearts are open. Let's relax!",
                               "No work on Sundays. I plan to do absolutely nothing, beautifully.",
                               "Sundays are for long walks and longer naps."};

const char* const kTheme[8][3] = {
    {"The cherry blossoms are dancing today. Did you see the petals on the pond?", "Hanami picnics under the blossoms are the best tradition ever.",
     "I tied a wish to a branch. It's a secret one!"},
    {"Keep your mittens on - the cold sneaks into your fingers here!", "Nothing beats hot soup after shovelling snow.",
     "The northern lights danced last night. Green and pink, like magic ribbons."},
    {"Stay in the shade at midday - the sand gets hot enough to bake bread!", "The desert stars are so bright out here. Like spilled sugar.",
     "A cool drink and a shady awning. That's desert luxury."},
    {"The tide's been bringing in the prettiest shells lately.", "Can you hear the waves? I fall asleep to them every night.",
     "Sea breeze, salty hair, sandy toes. Perfect."},
    {"The jungle is so loud! Parrots, frogs, monkeys... all gossiping.", "Watch out for vines - they love tripping newcomers.",
     "Fruit grows on every tree here. I haven't paid for a mango in years."},
    {"The frogs are singing their evening choir. Bass section's strong today.", "Mind the mud! It's friendly, but it doesn't let go.",
     "Fireflies over the swamp water look like floating lanterns."},
    {"The meadow's full of butterflies. I counted twenty before I lost count.", "Fresh bread, fresh flowers, fresh air. That's {village}.",
     "Lie in the grass and watch the clouds sometime. It's the best."},
    {"The old trees here creak like they're telling stories.", "I found a mushroom ring by the path. Fairies, probably.",
     "The forest smells of pine and rain. I could bottle it."}};

const char* const kRepeat[6][2] = {
    {"Back again? Yay! I'm still happy to see you!", "Hehe, we already chatted - but I never run out of things to say!"},
    {"We talked already. ...Fine. One more minute.", "You're persistent. I'll give you that."},
    {"Oh! Um... hello again. Twice in a day! Wow.", "I-I ran out of things to say... but I like you being here."},
    {"Did we talk already? Or was that a dream?", "Mm... deja vu. The nice kind."},
    {"Round two! Let's go!", "Again? You've got stamina! I like it!"},
    {"We spoke earlier. I've had three new thoughts since then.", "Ah, a follow-up! Very thorough of you."}};

const char* const kSleep[] = {"Zzz... five more minutes... zzz...", "Mmh... is it morning...? Zzz...", "Zzz... no, the cake is mine... zzz...",
                              "Zzz... *snore* ...zzz...", "Mm... pancakes... zzz..."};

const char* const kIntro[6][2] = {
    {"Oh my gosh, a new face! Hi hi hi! I'm {name}! Welcome to {village}!",
     "We're going to have the BEST time. Come talk to me whenever you like!"},
    {"Hmph. You're the newcomer everyone's chattering about. I'm {name}.",
     "Just don't make a racket. ...And welcome, I suppose."},
    {"Oh! Um... h-hello. I'm {name}. I live here, in {village}...",
     "S-sorry, I'm not good at this. But I'm glad you came. Really."},
    {"Mm? Oh, hello. I'm {name}. I had a feeling someone new would drift by today.",
     "Welcome to {village}. The clouds here are excellent."},
    {"Hey! New neighbour! I'm {name}! Firm handshake - perfect!",
     "If you ever want to race, climb or carry heavy things, I'm your villager!"},
    {"Ah, a newcomer. I'm {name}. I keep track of... well, most things around {village}.",
     "Should you have questions about local history, flora or fauna, I'm at your service."}};

const char* const kGift[6][4][2] = {
    // [personality][reaction+1: dislike, neutral, like, love]
    {{"Oh... um, thank you! I'll find a place for it. Somewhere.", "Hehe... that's... certainly a gift!"},
     {"Aww, thank you! That's really sweet of you!", "A present for me? You're so kind!"},
     {"Ooh, I really like this! Thank you thank you!", "This is great! You have such good taste!"},
     {"AAAH! I LOVE this! How did you know?! You're the best!", "This is my favourite thing EVER! I'm going to cry happy tears!"}},
    {{"What am I supposed to do with this? ...Hmph.", "No. Just... no. But thanks for the thought. I guess."},
     {"Hm. Thanks. I'll... keep it.", "Fine. It's fine. Thank you."},
     {"Oh. This is actually useful. Thanks.", "Hm! Not bad. Not bad at all."},
     {"...You remembered. This is perfect. Don't tell anyone I smiled.", "Now THIS is a gift. ...Thank you. Really."}},
    {{"Oh... um... thank you... I'm sure it's... nice...", "Th-thank you... I'll, um, treasure the thought..."},
     {"F-for me? Thank you... that's so kind...", "Oh! A gift... thank you..."},
     {"Oh, I like this a lot! Thank you so much...", "You noticed what I like? That makes me happy..."},
     {"Oh my... this is... I love it. I really, really love it!", "I... I don't know what to say. It's perfect. Thank you!"}},
    {{"Hmm... it has a strange energy. Not my colour of dream.", "Oh... thank you. I'll let it sit with the other mysteries."},
     {"A gift... how nice. It smells a bit like Tuesday.", "Thank you. I'll put it somewhere sunny."},
     {"Oh, this is lovely. It hums a happy little tune.", "Mm, I like this. It feels like a good dream."},
     {"This is... wonderful. Like catching a falling star!", "I've dreamt of this! Literally! Thank you!"}},
    {{"Ugh, what's this for? Can't lift it, can't eat it...", "Hm. Not exactly training fuel. Thanks anyway!"},
     {"Thanks! Every bit helps!", "Nice! A gift is a gift. Appreciated!"},
     {"Oh yeah, this is great! Thanks, champ!", "Sweet! This'll come in handy!"},
     {"YES! This is the best gift! Victory lap!", "You get me! You totally get me! Thank you!"}},
    {{"Ah. Hm. An... unusual specimen. I'll file it under 'misc'.", "I'm afraid this is outside my field of interest."},
     {"Thank you. A thoughtful gesture.", "How kind. I'll catalogue it properly."},
     {"Oh, splendid! This is quite interesting.", "Fascinating! Thank you very much."},
     {"Remarkable! This is exactly what I needed for my research!", "Oh my. This is extraordinary. Thank you, truly."}}};

const char* const kAlreadyGifted[6] = {
    "You already gave me something today! Save the next one for tomorrow - I love surprises!",
    "One gift a day is plenty. Any more and I'll have to say thank you twice.",
    "Oh! Um, you already gave me a gift today... that's more than enough...",
    "Another gift? The day's already full of nice things. Tomorrow, maybe?",
    "Whoa, one gift per day! Don't want you to run out of supplies!",
    "You've already been generous today. Let's not overwhelm my storage shelves."};

const char* const kBirthday[6] = {
    "It's my birthday today! Did you know? Of course you did! Hehe!",
    "Yes, it's my birthday. No, I don't want a fuss. ...Maybe a small fuss.",
    "Um... it's my birthday today... you're the first to say anything...",
    "Today's my birthday... I feel one year dreamier.",
    "Birthday! One more lap around the sun! Woo!",
    "Today marks another orbit of the sun for me. Statistically speaking, a happy one."};
const char* const kBirthdayGift[] = {"A birthday present! This is the best birthday ever!",
                                     "You brought me something on my birthday... I'm all warm inside.",
                                     "For my birthday? You're wonderful!"};

// ---- heart scenes: [personality][level][3 pages] ----
const char* const kScene[6][4][3] = {
    // Cheerful
    {{"Hey, can I tell you something? I used to be really lonely before {village}.",
      "Then I started baking for the neighbours, and suddenly everyone was my friend!",
      "Here - my secret recipe. Now you can make people smile too!"},
     {"I wrote you a letter! Don't read it in front of me, I'll get all giggly!",
      "There's a little something tucked inside too. Just because!", "Okay, I'm going to run away now! Bye!"},
     {"Can you keep a secret? Every night I leave a flower on the Mayor's doorstep.",
      "Nobody knows it's me! The Mayor thinks the flowers are magic.", "Now you know. That makes us secret flower partners!"},
     {"You know what? I think you're the best friend I've ever had.",
      "I wrote it all down so I'd never forget. It's a really long letter. Sorry!",
      "Promise you'll always come say hi? Pinky promise!"}},
    // Grumpy
    {{"Hmph. You keep coming back. Fine. Sit.", "My grandmother made this every winter. Said it fixed everything. It doesn't. But it helps.",
      "Take the recipe. Don't make it badly."},
     {"I don't do letters. So this is... a note. A long note.", "And something I didn't need. Don't make it weird.",
      "...You're welcome. Now shoo."},
     {"You want to know why I'm grumpy? Fine. I'm not. Not really.",
      "Being grumpy means people don't ask me for favours. Except you. You ask anyway.",
      "...Don't tell anyone I'm soft. I have a reputation."},
     {"I've lived in {village} a long time. Never had a friend like you.",
      "There. I said it. I wrote it too, in case you forgot.", "Now stop looking at me like that. ...Thanks for sticking around."}},
    // Shy
    {{"U-um... I made something for you. Well, the recipe for something.",
      "It's what I cook when I'm nervous. So I cook it a lot...", "I hope you like it. It's my favourite."},
     {"I... I wrote you a letter. It took eleven tries.", "There's a small gift too... please don't open it while I'm watching!",
      "Okay... bye! I mean... see you soon!"},
     {"Can I tell you a secret? I write stories. About {village}.", "Everyone in them is a little braver than in real life. Especially me.",
      "You're in them too. You're the hero, actually..."},
     {"When you first came, I was too scared to even say hello.", "Now you're my very best friend. I wrote it all down... in a letter.",
      "Thank you for being patient with me. I mean it."}},
    // Dreamy
    {{"I had a dream where you and I had a picnic on a cloud.", "We ate this. It tasted like sunshine. I wrote it down when I woke up.",
      "Here's the recipe. Dreams should be shared."},
     {"I found a letter in my head and wrote it on paper. It's for you.", "Plus a little treasure the river gave me. It wanted to meet you.",
      "Read it under the stars, if you can."},
     {"I'll tell you a secret... sometimes the stars talk back.", "Last night they said you'd find something wonderful soon.",
      "Shh. Don't tell the stars I told you."},
     {"In all my dreams lately, you're there. Smiling. Being kind.", "I think that means you're my best friend. In dreams and outside them.",
      "I wrote it down so the feeling wouldn't drift away."}},
    // Sporty
    {{"Hey! You've been keeping up with me lately. I'm impressed!", "Every champion needs good fuel. This is my power meal!",
      "Take the recipe. Eat it before big adventures!"},
     {"I wrote you a letter! It's mostly exclamation marks!", "And here's a little trophy - well, a gift. For being awesome!",
      "Keep training! I'm cheering for you!"},
     {"Wanna know a secret? I'm actually afraid of heights.", "I climb anyway. Every time. That's what courage is, right?",
      "Don't tell anyone. Especially not the mountain."},
     {"You're the best teammate I've ever had. Seriously.", "I wrote it in a letter so it's official. Like a medal you can read!",
      "Team us forever!"}},
    // Scholarly
    {{"I've been studying local cuisine. Purely academically.", "This recipe is the most efficient source of joy I've found.",
      "Please, take it. Knowledge should be shared."},
     {"I've written you a letter. Proper form, with footnotes.", "Enclosed is a small specimen from my collection. A gift.",
      "Please do reply... figuratively. Or literally. Either is fine."},
     {"May I confide something? I've never left {village}.", "Everything I know about the world, I learned from books... and from what you bring back.",
      "You're my window to everything out there. Thank you."},
     {"My research is complete. Conclusion: you are my dearest friend.", "The full findings are in this letter. Twenty pages. Peer-reviewed by my cat.",
      "Thank you for everything, truly."}}};
} // namespace

std::string Fill(const std::string& line, const NpcProfile& p, const char* weatherWord, const char* seasonName)
{
    std::string out;
    out.reserve(line.size() + 16);
    for (size_t i = 0; i < line.size(); ++i)
    {
        if (line[i] == '{')
        {
            const size_t e = line.find('}', i);
            if (e != std::string::npos)
            {
                const std::string tok = line.substr(i + 1, e - i - 1);
                if (tok == "name") out += p.first;
                else if (tok == "village") out += p.villageName;
                else if (tok == "weather") out += weatherWord ? weatherWord : "weather";
                else if (tok == "season") out += seasonName ? seasonName : "season";
                else if (tok == "role") out += RoleTitle(p.role);
                else out += line.substr(i, e - i + 1);
                i = e;
                continue;
            }
        }
        out += line[i];
    }
    return out;
}

const char* GreetingLine(Personality p, TimeSlot t, uint32_t h)
{
    return kGreet[static_cast<int>(p) % 6][static_cast<int>(t) % 4][h % 3];
}
const char* WeatherLine(WeatherTalk w, uint32_t h) { return kWeather[static_cast<int>(w) % 7][h % 3]; }
const char* SeasonLine(int season, uint32_t h) { return kSeason[season & 3][h % 4]; }
const char* FriendshipLine(Personality p, int hearts, uint32_t h)
{
    const int tier = hearts < 2 ? 0 : hearts < 5 ? 1 : hearts < 8 ? 2 : 3;
    return kTier[static_cast<int>(p) % 6][tier][h % 2];
}
const char* RoleLine(const std::string& role, bool sunday, uint32_t h)
{
    if (sunday && role.rfind("shop:", 0) == 0) return PickFrom(kSunday, h);
    for (const auto& r : kRole)
        if (role == r[0]) return r[1 + h % 3];
    return kRole[7][1 + h % 3];
}
const char* ThemeLine(Outfit o, uint32_t h) { return kTheme[static_cast<int>(o) % 8][h % 3]; }
const char* RepeatLine(Personality p, uint32_t h) { return kRepeat[static_cast<int>(p) % 6][h % 2]; }
const char* SleepTalkLine(uint32_t h) { return PickFrom(kSleep, h); }
std::vector<std::string> IntroPages(Personality p)
{
    return {kIntro[static_cast<int>(p) % 6][0], kIntro[static_cast<int>(p) % 6][1]};
}
const char* GiftLine(Personality p, int reaction, uint32_t h)
{
    const int r = reaction < -1 ? 0 : reaction > 2 ? 3 : reaction + 1;
    return kGift[static_cast<int>(p) % 6][r][h % 2];
}
const char* AlreadyGiftedLine(Personality p) { return kAlreadyGifted[static_cast<int>(p) % 6]; }
const char* BirthdayLine(Personality p) { return kBirthday[static_cast<int>(p) % 6]; }
const char* BirthdayGiftLine(uint32_t h) { return PickFrom(kBirthdayGift, h); }

std::vector<std::string> HeartScene(Personality p, int level)
{
    const auto& s = kScene[static_cast<int>(p) % 6][level & 3];
    return {s[0], s[1], s[2]};
}

std::string LetterText(Personality p, int level, const NpcProfile& npc)
{
    static const char* const kOpen[6] = {"Dear friend!!", "To you.", "D-dear friend,", "Dear dreamer,", "Hey champ!", "Dear colleague,"};
    static const char* const kBody[6][2] = {
        {"Every time you visit {village}, my day gets a little sparklier. I hope this gift makes yours sparkle too!",
         "You're my best friend in the whole wide world. I'm keeping a jar of happy memories, and most of them have you in them!"},
        {"Don't read too much into this. I had a spare. It's yours now. Use it.",
         "You're alright. Better than alright. I'm glad you're my friend. There. Written down. Permanent."},
        {"I wanted to say thank you for always being kind to me. It means more than I can say out loud.",
         "You're my best friend. I'm braver because of you. I hope we'll always be friends."},
        {"The wind told me you'd like this. The wind is usually right about these things.",
         "Even when I'm floating in my daydreams, I know where home is: {village}, with friends like you."},
        {"Keep pushing! You're getting stronger every day. Here's a little boost for your next adventure!",
         "Best teammate ever! Whatever mountain you climb next, I'll be cheering at the bottom. Loudly."},
        {"Enclosed please find a token of my appreciation for your many contributions to my studies.",
         "After extensive observation I can say with certainty: our friendship is my favourite discovery."}};
    std::string s = std::string(kOpen[static_cast<int>(p) % 6]) + "\n\n" + kBody[static_cast<int>(p) % 6][level >= 3 ? 1 : 0] +
                    "\n\n- " + npc.first + ", " + npc.villageName;
    return Fill(s, npc, nullptr, nullptr);
}

int TotalLineCount()
{
    return 6 * 4 * 3 + 7 * 3 + 4 * 4 + 6 * 4 * 2 + 8 * 3 + 3 + 8 * 3 + 6 * 2 + 5 + 6 * 2 + 6 * 4 * 2 + 6 + 6 + 3 + 6 * 4 * 3 + 12;
}
} // namespace village
