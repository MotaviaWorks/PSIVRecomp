/*
 * The cartridge's short names in full: see names.h.
 *
 * Its tables have room for ten letters of an enemy's name, of its attacks' and of the combinations', and eight of a
 * skill's: what didn't fit was squeezed, its vowels and blanks first. What each stands for was read beside the Japanese
 * cartridge's name for the same thing, which has the words whole ("CRMINHEADS" is Carmine Heads there, "C-RAY TUBE" a
 * cathode ray tube). Names that are whole, or made up, stay as they are; so does BURSTROC, which neither explains.
 */
#include "names.h"
#include "cart.h"

#include <stdlib.h>
#include <string.h>

typedef struct { const char *is, *full; } Short;
static const Short SHORT[] = {                        /* (in strcmp's order; as the menus write them: small letters after the first) */
    {"Acidbreath", "Acid Breath"}, {"Anothrgate", "Another Gate"}, {"Bladeshine", "Blade Shine"}, {"Blindheads", "Blind Heads"},
    {"Bloodsaber", "Blood Saber"}, {"C-Ray Tube", "Cathode Ray Tube"}, {"Carrion Cr", "Carrion Crawler"},
    {"Caterpillr", "Caterpillar"}, {"Chaosbrngr", "Chaos Bringer"}, {"Chaossorcr", "Chaos Sorcerer"},
    {"Chargcnnon", "Charge Cannon"}, {"Circuitbrk", "Circuit Breaker"}, {"Commndball", "Command Ball"},
    {"Condctthnd", "Conduct Thunder"}, {"Corrsion", "Corrosion"}, {"Crminheads", "Carmine Heads"}, {"Cyanicbomb", "Cyanic Bomb"},
    {"Darkmaraud", "Dark Marauder"}, {"Dbl Slash", "Double Slash"}, {"Dblslash", "Double Slash"}, {"Deathbearr", "Death Bearer"},
    {"Desrtleach", "Desert Leech"}, {"Destrocray", "Destroc Ray"}, {"Destruct", "Destruction"}, {"Dimensworm", "Dimension Worm"},
    {"Disruptarm", "Disrupt Arm"}, {"Dthspell", "Death Spell"}, {"Eliminat", "Eliminate"}, {"Firebreath", "Fire Breath"},
    {"Flamlaunch", "Flame Launcher"}, {"Flattrplnt", "Flatter Plant"}, {"Floatmine", "Float Mine"}, {"Flodbreath", "Flood Breath"},
    {"Flyscreamr", "Fly Screamer"}, {"Forceflash", "Force Flash"}, {"Fract Ooze", "Fractal Ooze"}, {"Frostsaber", "Frost Saber"},
    {"Grandcross", "Grand Cross"}, {"Gravitn", "Graviton"}, {"Hijammer", "Hyper Jammer"}, {"Holyword", "Holy Word"},
    {"Hungrymole", "Hungry Mole"}, {"Illusionst", "Illusionist"}, {"Imagiomage", "Imagio Mage"}, {"Infantworm", "Infant Worm"},
    {"Jr.Ooze", "Junior Ooze"}, {"Lasrcannon", "Laser Cannon"}, {"Lethal Img", "Lethal Image"}, {"Lghtbreath", "Lightning Breath"},
    {"Lifedeletr", "Life Deleter"}, {"Lightshowr", "Lightning Shower"}, {"Lovel Eyes", "Lovely Eyes"},
    {"Mag.Barrir", "Magic Barrier"}, {"Medic Pw", "Medical Power"}, {"Micromissl", "Micro Missile"}, {"Mindblst", "Mind Blast"},
    {"Mistralgec", "Mistral Gecko"}, {"Monsterfly", "Monster Fly"}, {"Moonshad", "Moonshade"}, {"Motrcannon", "Motor Cannon"},
    {"N-Spher", "N-Sphere"}, {"Neowhistle", "Neo Whistle"}, {"Outerbeast", "Outer Beast"}, {"Paradinblw", "Paladin Blow"},
    {"Phononmasr", "Phonon Maser"}, {"Poisonmist", "Poison Mist"}, {"Posession", "Possession"}, {"Posibolt", "Positron Bolt"},
    {"Protectbit", "Protector Bit"}, {"Purfylight", "Purify Light"}, {"Sat.Minion", "Satellite Minion"},
    {"Shadmirage", "Shade Mirage"}, {"Shadowbind", "Shadow Bind"}, {"Shadowsabr", "Shadow Saber"}, {"Shdwbreath", "Shadow Breath"},
    {"Shootinstr", "Shooting Star"}, {"Silentwave", "Silent Wave"}, {"Soldrfiend", "Soldier Fiend"}, {"Spiral Bld", "Spiral Blade"},
    {"St. Fire", "Saint Fire"}, {"Stasisball", "Stasis Ball"}, {"Stasisbm", "Stasis Beam"}, {"Stoneheads", "Stone Heads"},
    {"Strnglight", "Strange Light"}, {"Techmaster", "Tech Master"}, {"Th.Grid", "Thunder Grid"}, {"Thndhalbrt", "Thunder Halberd"},
    {"Thndrblast", "Thunder Blast"}, {"Throwlancr", "Throw Lancer"}, {"Triblaster", "Tri-Blaster"}, {"Vopalsphre", "Vorpal Sphere"},
    {"Zios Guard", "Zio's Guard"},
};

static int by_name(const void *a, const void *b) { return strcmp((const char *)a, ((const Short *)b)->is); }

const char *names_full(const char *s) {
    if (!s || psiv_cart != CART_USA) return NULL;
    const Short *e = bsearch(s, SHORT, sizeof SHORT / sizeof *SHORT, sizeof *SHORT, by_name);
    return e ? e->full : NULL;
}
