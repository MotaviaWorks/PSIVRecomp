/*
 * The cartridge's short names in full: see names.h.
 *
 * Its tables have room for ten letters of an enemy's name, of its attacks', of the combinations' and of an item's, and
 * eight of a skill's: what didn't fit was squeezed, its vowels and blanks first. What each stands for was read beside the
 * Japanese cartridge's name for the same thing, which has the words whole ("CRMINHEADS" is Carmine Heads there, "C-RAY
 * TUBE" a cathode ray tube). An item's hyphen is a blank here, as the game's own people write it ("the Land Rover"),
 * but for the few they say with one ("Psycho-wand", "Aero-Prism", "Alis-Sword", "Penguin-feed"). Names that are whole,
 * or made up, stay as they are; so does BURSTROC, which neither explains.
 */
#include "names.h"
#include "cart.h"

#include <stdlib.h>
#include <string.h>

typedef struct { const char *is, *full; } Short;
static const Short SHORT[] = {                        /* (in strcmp's order; as the menus write them: small letters after the first) */
    {"Acidbreath", "Acid Breath"}, {"Algo-Ring", "Algo Ring"}, {"Anothrgate", "Another Gate"}, {"Bladeshine", "Blade Shine"},
    {"Blindheads", "Blind Heads"}, {"Bloodsaber", "Blood Saber"}, {"Broad-Axe", "Broad Axe"}, {"C-Ray Tube", "Cathode Ray Tube"},
    {"Canceller", "Stealth Canceller"}, {"Carrion Cr", "Carrion Crawler"}, {"Caterpillr", "Caterpillar"},
    {"Chaosbrngr", "Chaos Bringer"}, {"Chaossorcr", "Chaos Sorcerer"}, {"Chargcnnon", "Charge Cannon"},
    {"Circuitbrk", "Circuit Breaker"}, {"Commndball", "Command Ball"}, {"Compo-Armr", "Composite Armor"},
    {"Compo-Gear", "Composite Gear"}, {"Condctthnd", "Conduct Thunder"}, {"Controlkey", "Control Key"}, {"Corrsion", "Corrosion"},
    {"Crbn-Crown", "Carbon Crown"}, {"Crbn-Helm", "Carbon Helm"}, {"Crbn-Suit", "Carbon Suit"}, {"Crbnshield", "Carbon Shield"},
    {"Crmc-Armor", "Ceramic Armor"}, {"Crmc-Gear", "Ceramic Gear"}, {"Crmc-Helm", "Ceramic Helm"}, {"Crmc-Knife", "Ceramic Knife"},
    {"Crmc-Mail", "Ceramic Mail"}, {"Crmc-Sword", "Ceramic Sword"}, {"Crmcshield", "Ceramic Shield"},
    {"Crminheads", "Carmine Heads"}, {"Cure-Paral", "Cure Paralysis"}, {"Cyanicbomb", "Cyanic Bomb"}, {"Cyber-Suit", "Cyber Suit"},
    {"Darkmaraud", "Dark Marauder"}, {"Dbl Slash", "Double Slash"}, {"Dblslash", "Double Slash"}, {"Deathbearr", "Death Bearer"},
    {"Defeat-Axe", "Defeat Axe"}, {"Desrtleach", "Desert Leech"}, {"Destrocray", "Destroc Ray"}, {"Destruct", "Destruction"},
    {"Dezo-Ring", "Dezolis Ring"}, {"Dimensworm", "Dimension Worm"}, {"Disruptarm", "Disrupt Arm"}, {"Dream-Rod", "Dream Rod"},
    {"Dthspell", "Death Spell"}, {"Eclpstorch", "Eclipse Torch"}, {"Eliminat", "Eliminate"}, {"Elst-Armor", "Elastite Armor"},
    {"Elst-Gear", "Elastite Gear"}, {"Firebreath", "Fire Breath"}, {"Flamesword", "Flame Sword"}, {"Flamlaunch", "Flame Launcher"},
    {"Flattrplnt", "Flatter Plant"}, {"Floatmine", "Float Mine"}, {"Flodbreath", "Flood Breath"}, {"Flyscreamr", "Fly Screamer"},
    {"Force-Cane", "Force Cane"}, {"Forceflash", "Force Flash"}, {"Fract Ooze", "Fractal Ooze"}, {"Frademantl", "Frade Mantle"},
    {"Frostsaber", "Frost Saber"}, {"Genocyclaw", "Genocide Claw"}, {"Grandcross", "Grand Cross"}, {"Gravitn", "Graviton"},
    {"Grpt-Crown", "Graphite Crown"}, {"Grpt-Suit", "Graphite Suit"}, {"Grptshield", "Graphite Shield"},
    {"Guard-Claw", "Guardian Claw"}, {"Guard-Mail", "Guardian Mail"}, {"Guard-Robe", "Guardian Robe"},
    {"Guard-Rod", "Guardian Rod"}, {"Guardarmor", "Guardian Armor"}, {"Guardshild", "Guardian Shield"},
    {"Guardsword", "Guardian Sword"}, {"Head-Gear", "Head Gear"}, {"Hijammer", "Hyper Jammer"}, {"Holyword", "Holy Word"},
    {"Hungrymole", "Hungry Mole"}, {"Hunt-Knife", "Hunter Knife"}, {"Ice-Digger", "Ice Digger"}, {"Illusionst", "Illusionist"},
    {"Imagiomage", "Imagio Mage"}, {"Infantworm", "Infant Worm"}, {"Jr.Ooze", "Junior Ooze"}, {"Laco-Armor", "Laconia Armor"},
    {"Laco-Axe", "Laconia Axe"}, {"Laco-Claw", "Laconia Claw"}, {"Laco-Crown", "Laconia Crown"}, {"Laco-Gear", "Laconia Gear"},
    {"Laco-Helm", "Laconia Helm"}, {"Laco-Mail", "Laconia Mail"}, {"Laco-Rod", "Laconia Rod"}, {"Laco-Sword", "Laconia Sword"},
    {"Lacocirclt", "Laconia Circlet"}, {"Lacodagger", "Laconia Dagger"}, {"Lacoshield", "Laconia Shield"},
    {"Lacoslashr", "Laconia Slasher"}, {"Land-Rover", "Land Rover"}, {"Lasr-Axe", "Laser Axe"}, {"Lasr-Claw", "Laser Claw"},
    {"Lasr-Knife", "Laser Knife"}, {"Lasr-Sword", "Laser Sword"}, {"Lasrbarrir", "Laser Barrier"}, {"Lasrcannon", "Laser Cannon"},
    {"Lasrslashr", "Laser Slasher"}, {"Lethal Img", "Lethal Image"}, {"Lghtbreath", "Lightning Breath"},
    {"Lifedeletr", "Life Deleter"}, {"Lightshowr", "Lightning Shower"}, {"Lovel Eyes", "Lovely Eyes"},
    {"Lthr-Band", "Leather Band"}, {"Lthr-Cloth", "Leather Cloth"}, {"Lthr-Crown", "Leather Crown"}, {"Lthr-Helm", "Leather Helm"},
    {"Lthrshield", "Leather Shield"}, {"Mag.Barrir", "Magic Barrier"}, {"Mahlaydggr", "Mahlay Dagger"},
    {"Mahlaymail", "Mahlay Mail"}, {"Mahlayring", "Mahlay Ring"}, {"Mahlayshld", "Mahlay Shield"}, {"Medic Pw", "Medical Power"},
    {"Micromissl", "Micro Missile"}, {"Mindblst", "Mind Blast"}, {"Mistralgec", "Mistral Gecko"}, {"Monsterfly", "Monster Fly"},
    {"Moon-Dew", "Moon Dew"}, {"Moonshad", "Moonshade"}, {"Moonslashr", "Moon Slasher"}, {"Mota-Ring", "Motavia Ring"},
    {"Motrcannon", "Motor Cannon"}, {"N-Spher", "N-Sphere"}, {"Napalmshot", "Napalm Shot"}, {"Neowhistle", "Neo Whistle"},
    {"Outerbeast", "Outer Beast"}, {"Palma-Ring", "Palma Ring"}, {"Paradinblw", "Paladin Blow"}, {"Pengu-Feed", "Penguin-Feed"},
    {"Phantarobe", "Phantasm Robe"}, {"Phononmasr", "Phonon Maser"}, {"Photnerasr", "Photon Eraser"}, {"Plsm-Claw", "Plasma Claw"},
    {"Plsm-Field", "Plasma Field"}, {"Plsm-Rifle", "Plasma Rifle"}, {"Plsm-Sword", "Plasma Sword"}, {"Plsmdagger", "Plasma Dagger"},
    {"Plsmlaunch", "Plasma Launcher"}, {"Poisonmist", "Poison Mist"}, {"Posession", "Possession"}, {"Posibolt", "Positron Bolt"},
    {"Pow-Shield", "Power Shield"}, {"Protectbit", "Protector Bit"}, {"Psy-Circlt", "Psy Circlet"}, {"Psy-Crown", "Psy Crown"},
    {"Psy-Mail", "Psy Mail"}, {"Psy-Robe", "Psy Robe"}, {"Psy-Shield", "Psy Shield"}, {"Psyco-Wand", "Psycho-Wand"},
    {"Pulse-Lasr", "Pulse Laser"}, {"Pulsevulcn", "Pulse Vulcan"}, {"Purfylight", "Purify Light"}, {"Repair-Kit", "Repair Kit"},
    {"Rflc-Mail", "Reflect Mail"}, {"Rflc-Robe", "Reflect Robe"}, {"Rflcshield", "Reflect Shield"}, {"Rykr-Ring", "Rykros Ring"},
    {"Saber-Claw", "Saber Claw"}, {"Sat.Minion", "Satellite Minion"}, {"Shadmirage", "Shade Mirage"}, {"Shadowbind", "Shadow Bind"},
    {"Shadowsabr", "Shadow Saber"}, {"Shadwblade", "Shadow Blade"}, {"Shdwbreath", "Shadow Breath"},
    {"Shootinstr", "Shooting Star"}, {"Silentwave", "Silent Wave"}, {"Silv-Crown", "Silver Crown"}, {"Silv-Helm", "Silver Helm"},
    {"Silv-Mail", "Silver Mail"}, {"Silv-Mantl", "Silver Mantle"}, {"Silv-Rod", "Silver Rod"}, {"Silvcirclt", "Silver Circlet"},
    {"Silvr-Tusk", "Silver Tusk"}, {"Silvshield", "Silver Shield"}, {"Sol-Dew", "Sol Dew"}, {"Soldrfiend", "Soldier Fiend"},
    {"Sonicbustr", "Sonic Buster"}, {"Spacedarmr", "Spaced Armor"}, {"Spiral Bld", "Spiral Blade"}, {"St. Fire", "Saint Fire"},
    {"Star-Dew", "Star Dew"}, {"Stasisball", "Stasis Ball"}, {"Stasisbm", "Stasis Beam"}, {"Stel-Sword", "Steel Sword"},
    {"Stoneheads", "Stone Heads"}, {"Strnglight", "Strange Light"}, {"Struggl-Ax", "Struggle Axe"}, {"Stun-Shot", "Stun Shot"},
    {"Swift-Helm", "Swift Helm"}, {"Techmaster", "Tech Master"}, {"Th.Grid", "Thunder Grid"}, {"Thndhalbrt", "Thunder Halberd"},
    {"Thndrblast", "Thunder Blast"}, {"Throwlancr", "Throw Lancer"}, {"Thundrclaw", "Thunder Claw"},
    {"Titn-Armor", "Titanium Armor"}, {"Titn-Axe", "Titanium Axe"}, {"Titn-Crown", "Titanium Crown"},
    {"Titn-Gear", "Titanium Gear"}, {"Titn-Helm", "Titanium Helm"}, {"Titn-Mail", "Titanium Mail"},
    {"Titn-Sword", "Titanium Sword"}, {"Titndagger", "Titanium Dagger"}, {"Titnshield", "Titanium Shield"},
    {"Titnslashr", "Titanium Slasher"}, {"Tornddaggr", "Tornado Dagger"}, {"Triblaster", "Tri-Blaster"},
    {"Vopalsphre", "Vorpal Sphere"}, {"Wave-Shot", "Wave Shot"}, {"Whitemantl", "White Mantle"}, {"Wood-Cane", "Wood Cane"},
    {"Woodcarvin", "Wood Carving"}, {"Zios Guard", "Zio's Guard"}, {"Zirc-Gear", "Zirconium Gear"},
    {"Zircoarmer", "Zirconium Armor"},
};

static int by_name(const void *a, const void *b) { return strcmp((const char *)a, ((const Short *)b)->is); }

const char *names_full(const char *s) {
    if (!s || psiv_cart != CART_USA) return NULL;
    const Short *e = bsearch(s, SHORT, sizeof SHORT / sizeof *SHORT, sizeof *SHORT, by_name);
    return e ? e->full : NULL;
}

int names_in_line(char *s, size_t n) {
    char out[256], word[24];
    size_t k = 0;
    int any = 0;
    if (!s || psiv_cart != CART_USA || strlen(s) >= sizeof out) return 0;
    for (const char *c = s; *c;) {
        const char *e = c;
        while (*e && *e != ' ') e++;
        const char *to = e;                                  /* (its last mark is the sentence's: "LTHR-CLOTH.") */
        while (to > c && strchr(".,!?:", to[-1])) to--;
        size_t len = (size_t)(to - c);
        const char *full = NULL;
        if (len > 2 && len < sizeof word) {
            int first = 1;
            for (size_t i = 0; i < len; i++) {               /* as the menus write names, whatever the line has */
                char l = c[i];
                int upper = l >= 'A' && l <= 'Z', lower = l >= 'a' && l <= 'z';
                word[i] = first && lower ? (char)(l - 'a' + 'A') : !first && upper ? (char)(l - 'A' + 'a') : l;
                first = l == '-' || l == '.';
            }
            word[len] = 0;
            full = c[0] >= 'A' && c[0] <= 'Z' ? names_full(word) : NULL;
        }
        size_t put = full ? strlen(full) : len, rest = (size_t)(e - to) + (*e == ' ');
        if (k + put + rest >= sizeof out || k + put + rest >= n) return 0;
        memcpy(out + k, full ? full : c, put);
        k += put;
        memcpy(out + k, to, rest);
        k += rest;
        any |= full != NULL;
        c = to + rest;
    }
    out[k] = 0;
    if (any) memcpy(s, out, k + 1);
    return any;
}
