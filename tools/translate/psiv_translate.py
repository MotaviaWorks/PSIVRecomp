#!/usr/bin/env python3
"""PSIV Recomp: the translators' tool.

Reads the dialogue out of YOUR Phantasy Star IV (USA) ROM into a workbook (a .csv any spreadsheet
opens), checks a translation written into it, and writes the pack to share: your translation alone,
by line number, with none of the game's own words in it.

  python psiv_translate.py extract ROM [-o psiv-dialogue.csv]
  python psiv_translate.py check   WORKBOOK [--rom ROM]
  python psiv_translate.py pack    WORKBOOK --language NAME [-o psiv-NAME.txt] [--rom ROM]

Python 3.8 or later, nothing else. README.md beside this file is the translators' guide.

How the game keeps its dialogue: 43 banks, each compressed (Kosinski) in the ROM and unpacked whole
into memory when its part of the game loads. A bank is a run of lines, each ended by $FF and found by
its number. A line is letters (the dialogue's own character codes) and control codes $F0-$FF, some
followed by bytes of their own:
  $F2 an action (panels, sounds, flags)   $F4 a portrait          $F5 a yes / no choice (two lines)
  $F6 an event                            $F7 $FE ends            $F9 a pause
  $FA a line to jump to if a flag is set  $FC a new line          $FD the page ends: wait for a button
"""
import argparse
import csv
import hashlib
import io
import re
import sys
import unicodedata

ROM_SHA1 = 'bc7ff6d6a8408f38562bc610f24645cad6c42629'      # Phantasy Star IV (USA), as a plain .bin
# where each bank starts in that ROM (DialogueTree1 .. DialogueTree43)
BANKS = [0x1DF600, 0x1E0190, 0x1E0BA0, 0x1E1980, 0x1E2680, 0x1E32A0, 0x1E3F40, 0x1E4E20, 0x1E5740,
         0x1E6380, 0x1E6FE0, 0x1E7D50, 0x1E89E0, 0x1E99F0, 0x1EA8C0, 0x1EB1A0, 0x1EBA90, 0x1EC870,
         0x1ED360, 0x1EDCA0, 0x1EE9B0, 0x1EF130, 0x1EFA80, 0x1F0620, 0x1F10C0, 0x1F1AD0, 0x1F2400,
         0x1F2DF0, 0x1F3A90, 0x1F4570, 0x1F4F70, 0x1F5A70, 0x1F6320, 0x1F7190, 0x1F81B0, 0x1F9020,
         0x1F9580, 0x1FA480, 0x1FAAC0, 0x1FB610, 0x1FC3B0, 0x1FC920, 0x1FD7A0]
# The portrait code has a second byte in the banks spoken from the camp menu's Talk (the game reads
# it only there): banks 31 and 32.
TWO_BYTE_PORTRAIT = {31, 32}
ACTION_BYTES = {0x00: 2, 0x03: 1, 0x04: 1, 0x0B: 1}        # the bytes an action takes after its number
PORTRAITS = {1: 'Chaz', 2: 'Alys', 3: 'Hahn', 4: 'Rune', 5: 'Gryz', 6: 'Rika', 7: 'Demi', 8: 'Wren',
             9: 'Raja', 0xA: 'Kyra', 0xB: 'Seth', 0xC: 'Saya', 0xD: 'Holt', 0xE: 'the principal',
             0xF: 'Dorin', 0x10: 'Pana', 0x11: "the Hunters' Guild receptionist", 0x12: 'the baker',
             0x13: 'Zio', 0x14: 'Juza', 0x15: 'Gyuna', 0x16: 'an Esper', 0x17: 'an Esper',
             0x18: 'the Esper chief', 0x19: 'the Esper chief', 0x1A: 'a Gumbious priest',
             0x1B: 'the Gumbious bishop', 0x1C: 'Lashiec', 0x1D: 'Xe-A-Thoul', 0x1E: 'Xe-A-Thoul',
             0x1F: 'Xe-A-Thoul', 0x20: 'the fortune teller', 0x21: 'D-Elm-Lars', 0x22: 'Alys (wounded)',
             0x23: 'Re-Faze', 0x24: 'the missing student', 0x25: 'Tallas', 0x26: 'the dying boy',
             0x27: 'Sekreas'}

# the dialogue's character codes (the game's script/charset)
CHARS = {0: ' ', 0x35: '.', 0x36: "'", 0x37: ',', 0x38: '·', 0x39: ':', 0x3A: '!', 0x3B: '?',
         0x3C: '-', 0x3D: '“', 0x3E: '”', 0x3F: '%'}
CHARS.update({1 + i: chr(ord('A') + i) for i in range(26)})
CHARS.update({27 + i: chr(ord('a') + i) for i in range(26)})
CHARS.update({64 + i: chr(ord('0') + i) for i in range(10)})

# where in the game each bank is heard (for the workbook's "where" column)
WHERE = ['Piata: the Academy, the inn, the shops', 'Piata: the town, the dormitory', 'Mile, Birth Valley',
         'Mile, Zema', 'Krup', 'story scenes (Krup, the Psycho-Wand)', 'Molcum, Tonoe, the valley maze',
         'Nalya, the wreckage', 'Kadary', 'Aiedo: its houses and shops', 'Aiedo: the town, the prison',
         'Monsen', "Termi, Zio's fort, the Plate System", "Tyler, Raja's temple, the hangar", 'Ryuon',
         "Ryuon's pub", 'the Climate Center, Zosa, Myst Vale', 'Meese: its houses and shops', 'Meese, Reshel',
         "the Espers' mansion: Elsydeon's cave, the Inner Sanctuary", "the Espers' mansion", 'the Air Castle',
         'Jut', 'Torinco', "Uzo, the Rappies' cave", "the Hunters' Guild", "the Hunters' Guild: its requests",
         'things looked at (1)', 'things looked at (2)', 'things looked at (3)', "the camp menu's Talk (1)",
         "the camp menu's Talk (2)", "the Academy's basement, the principal's office",
         'Ladea Tower, the Bio-Plant', 'Nurvus, Zelan, Kuran', 'Nurvus: Zio', 'Gumbious: story scenes',
         'Gumbious', 'the spaceports, Rykros: story scenes', "Le Roof's room, the Tower of Courage",
         'the Towers of Strength, Courage and Anger',
         "the ending, the Soldier's Temple, the Edge, the island's cave",
         'the world maps, the Weapon Plant, Vahal Fort']

# The windows' character codes (names, menus, messages): pairs of a code in hex and its character.
WIN_CHARS = {int(m[:2], 16): m[2] for m in re.findall(r'[0-9A-F]{2}.', "00 01A02B03C04D05E06F07G08H09I0AJ0BK0CL0DM0EN0FO10P11Q12R13S14T15U16V17W18X19Y1AZ1B01C11D21E31F420521623831-32!33?34:37,39a3Ab3Bc3Cd3De3Ef3Fg40h41i42j43k44l45m46n47o48p49q4Ar4Bs4Ct4Du4Ev4Fw50x51y52z53.54'77/80A81B82C83D84E86G87H88I8AK8BL8CM8DN8EO8FP91R92S93T94U96W97X98YA51A62A84B3:")}
# The game's short text: a heading, its character set (0 the windows', 1 the dialogue's) and its entries,
# each an address and the length of each of its lines (the lines stand one byte, a new line, apart).
# Numbers only: the words are read from the ROM.
SHORT_TABLES = """\
Enemy names|0|280D42.5;280D48.A;280D53.A;280D5E.A;280D69.A;280D74.A;280D7F.A;280D8A.6;280D91.7;280D99.A;280DA4.A;280DAF.A;280DBA.9;280DC4.A;280DCF.7;280DD7.7;280DDF.A;280DEA.5;280DF0.7;280DF8.7;280E00.7;280E08.7;280E10.A;280E1B.9;280E25.A;280E30.8;280E39.A;280E44.7;280E4C.A;280E57.A;280E62.7;280E6A.A;280E75.A;280E80.4;280E85.8;280E8E.7;280E96.9;280EA0.9;280EAA.A;280EB5.5;280EBB.A;280EC6.9;280ED0.A;280EDB.A;280EE6.9;280EF0.A;280EFB.A;280F06.9;280F10.8;280F19.A;280F24.A;280F2F.6;280F36.8;280F3F.9;280F49.7;280F51.6;280F58.9;280F62.A;280F6D.A;280F78.A;280F83.A;280F8E.A;280F99.8;280FA2.8;280FAB.A;280FB6.A;280FC1.A;280FCC.9;280FD6.6;280FDD.9;280FE7.A;280FF2.A;280FFD.A;281008.A;281013.A;28101E.A;281029.A;281034.A;28103F.9;281049.8;281052.9;28105C.A;281067.9;281071.6;281078.A;281083.7;28108B.9;281095.8;28109E.A;2810A9.8;2810B2.6;2810B9.8;2810C2.7;2810CA.9;2810D4.A;2810DF.9;2810E9.7;2810F1.A;2810FC.A;281107.9;281111.A;28111C.A;281127.6;28112E.A;281139.6;281140.A;28114B.5;281151.7;281159.7;281161.6;281168.5;28116E.A;281179.A;281184.A;28118F.4;281194.8;28119D.6;2811A4.A;2811AF.9;2811B9.A;2811C4.7;2811CC.7;2811D4.A;2811DF.A;2811EA.A;2811F5.A;281200.4;281205.7;28120D.7;281215.7;28121D.7;281225.7;28122D.7;281235.7;28123D.7;281245.7;28124D.9;281257.A;281262.A;28126D.3;281271.3;281275.8;28127E.8;281287.8;281290.9;28129A.8;2812A3.A;2812AE.5;2812B4.A;2812BF.A;2812CA.A;2812D5.A;2812E0.3
Enemy attacks|0|2812E4.7;2812EC.A;2812F7.8;281300.A;28130B.9;281315.7;28131D.7;281325.A;281330.A;28133B.9;281345.A;281350.7;281358.7;281360.A;28136B.A;281376.6;28137D.6;281384.6;28138B.A;281396.7;28139E.A;2813A9.5;2813AF.7;2813B7.9;2813C1.A;2813CC.A;2813D7.7;2813DF.A;2813EA.7;2813F2.5;2813F8.9;281402.A;28140D.A;281418.A;281423.A;28142E.A;281439.9;281443.5;281449.5;28144F.5;281455.5;28145B.5;281461.6;281468.8;281471.5;281477.5;28147D.3;281481.A;28148C.3;281490.5;281496.A;2814A1.5;2814A7.5;2814AD.A;2814B8.A;2814C3.A;2814CE.9;2814D8.7;2814E0.7;2814E8.A;2814F3.A;2814FE.5;281504.A;28150F.3;281513.7;28151B.9;281525.A;281530.3;281534.3;281538.3;28153C.3;281540.5;281546.5;28154C.9;281556.A;281561.8;28156A.8;281573.8;28157C.4;281581.9;28158B.8;281594.6;28159B.9;2815A5.A;2815B0.6;2815B7.A;2815C2.5;2815C8.A;2815D3.A;2815DE.6;2815E5.6;2815EC.A;2815F7.6;2815FE.5;281604.A;28160F.9;281619.A;281624.9;28162E.8;281637.A;281642.A;28164D.A;281658.7;281660.7;281668.9;281672.A;28167D.A;281688.A;281693.A;28169E.A;2816A9.7;2816B1.A
Combination and vehicle attacks|0|28554C.A;285557.A;285562.8;28556B.A;285576.A;285581.A;28558C.A;285597.A;2855A2.9;2855AC.A;2855B7.A;2855C2.A;2855CD.A;2855D8.8;285630.7;285638.7;285640.7;285648.7;285650.6;285657.7;28565F.7;285667.7
Techniques|0|2AB622.3;2AB626.5;2AB62C.5;2AB632.3;2AB636.5;2AB63C.5;2AB642.3;2AB646.5;2AB64C.5;2AB652.3;2AB656.5;2AB65C.5;2AB662.3;2AB666.5;2AB66C.5;2AB672.5;2AB678.5;2AB67E.3;2AB682.5;2AB688.5;2AB68E.5;2AB694.5;2AB69A.5;2AB6A0.3;2AB6A4.5;2AB6AA.5;2AB6B0.3;2AB6B4.5;2AB6BA.5;2AB6C0.5;2AB6C6.5;2AB6CC.5;2AB6D2.5;2AB6D8.4;2AB6DD.5;2AB6E3.5;2AB6E9.5;2AB6EF.5;2AB6F5.5;2AB6FB.5
Skills|0|2AB702.8;2AB70B.8;2AB714.8;2AB71D.6;2AB724.5;2AB72A.6;2AB731.6;2AB738.8;2AB741.7;2AB749.4;2AB74E.6;2AB755.5;2AB75B.6;2AB762.8;2AB76B.8;2AB774.8;2AB77D.6;2AB784.8;2AB78D.8;2AB796.7;2AB79E.8;2AB7A7.4;2AB7AC.5;2AB7B2.5;2AB7B8.8;2AB7C1.8;2AB7CA.7;2AB7D2.8;2AB7DB.6;2AB7E2.6;2AB7E9.5;2AB7EF.8;2AB7F8.8;2AB801.5;2AB807.8;2AB810.6;2AB817.8;2AB820.7;2AB828.7;2AB830.8;2AB839.5;2AB83F.7;2AB847.6;2AB84E.7;2AB856.8;2AB85F.8;2AB868.6;2AB86F.8;2AB878.6;2AB87F.4;2AB884.6;2AB88B.5;2AB891.7;2AB899.7
Battle messages|0|27E5B0.8;27E5BA.8;27E5C3.4;27E5C8.8;27E5D4.10;27E5E5.10;27E5F6.10;27E607.10;27E619.F;27E629.E;27E638.E;27E647.F;27E657.E;27E666.B;27E672.9;27E688.A;27E693.B;27E6A3.F;27E6B7.10;27E6C8.C;27E6D8.E;27E6E9.5;27E6F0.5;27E6F7.4;27E6FC.10;27E70E.7;27E716.B;27E722.E;27E732.D;27E74A.B;27E756.6;27E75E.5;27E764.5;27E76A.3;27E76E.7;27E776.5;27E77C.7;27E784.12;27E798.10;27E7AA.10;27E7BE.3;27E7C2.2;27E7C6.9;27E7D0.8;27E7D9.5;27E7DF.6;27E7E6.3;27E7EA.3;27E7EE.E;27E7FE.10;27E810.E;27E820.F;27E830.11;27E842.F;27E852.F;27E862.A;27E86E.6;27E876.12
Item names|0|2AAFB4.6;2AAFBB.A;2AAFC6.9;2AAFD0.A;2AAFDB.9;2AAFE5.A;2AAFF0.9;2AAFFA.A;2AB005.7;2AB00D.A;2AB018.9;2AB022.A;2AB02D.9;2AB037.A;2AB042.7;2AB04A.9;2AB054.A;2AB05F.A;2AB06A.A;2AB075.A;2AB080.8;2AB089.9;2AB093.9;2AB09D.A;2AB0A8.9;2AB0B2.A;2AB0BD.7;2AB0C5.9;2AB0CF.A;2AB0DA.A;2AB0E5.A;2AB0F0.4;2AB0F5.A;2AB100.A;2AB10B.A;2AB116.A;2AB121.A;2AB12C.9;2AB136.9;2AB140.A;2AB14B.9;2AB155.A;2AB160.8;2AB169.A;2AB174.9;2AB17E.9;2AB188.8;2AB191.A;2AB19C.A;2AB1A7.9;2AB1B1.8;2AB1BA.A;2AB1C5.9;2AB1CF.A;2AB1DA.A;2AB1E5.8;2AB1EE.A;2AB1F9.A;2AB204.9;2AB20E.A;2AB219.9;2AB223.A;2AB22E.A;2AB239.A;2AB244.9;2AB24E.A;2AB259.A;2AB264.8;2AB26D.A;2AB278.A;2AB283.9;2AB28D.A;2AB298.9;2AB2A2.A;2AB2AD.9;2AB2B7.A;2AB2C2.A;2AB2CD.A;2AB2D8.A;2AB2E3.A;2AB2EE.9;2AB2F8.A;2AB303.A;2AB30E.A;2AB319.A;2AB324.A;2AB32F.9;2AB339.A;2AB344.9;2AB34E.A;2AB359.A;2AB364.9;2AB36E.A;2AB379.9;2AB383.A;2AB38E.A;2AB399.9;2AB3A3.8;2AB3AC.A;2AB3B7.A;2AB3C2.A;2AB3CD.A;2AB3D8.9;2AB3E2.9;2AB3EC.A;2AB3F7.A;2AB402.A;2AB40D.A;2AB418.A;2AB423.A;2AB42E.A;2AB439.9;2AB443.A;2AB44E.A;2AB459.A;2AB464.A;2AB46F.A;2AB47A.7;2AB482.8;2AB48B.8;2AB494.A;2AB49F.A;2AB4AA.7;2AB4B2.A;2AB4BD.8;2AB4C6.6;2AB4CD.7;2AB4D5.8;2AB4DE.A;2AB4E9.8;2AB4F2.8;2AB4FB.8;2AB504.8;2AB50D.7;2AB515.A;2AB520.A;2AB52B.A;2AB536.A;2AB541.8;2AB54A.7;2AB552.8;2AB55B.A;2AB566.A;2AB571.A;2AB57C.9;2AB586.A;2AB591.A;2AB59C.7;2AB5A4.A;2AB5AF.A;2AB5BA.A;2AB5C5.9;2AB5CF.A;2AB5DA.9;2AB5E4.A;2AB5EF.9;2AB5F9.9;2AB603.9;2AB60D.9;2AB617.A
Item descriptions|1|2AC944.14+6;2AC960.15+6;2AC97D.10;2AC98E.15+17;2AC9BC.17+13;2AC9E8.18+F;2ACA11.18+F;2ACA3A.16;2ACA51.16+7;2ACA70.15+A;2ACA91.17+16;2ACAC0.17+18;2ACAF1.10+15;2ACB18.15+18;2ACB47.15+18;2ACB76.14+16;2ACBA2.17+15;2ACBD0.11+F;2ACBF2.12+F;2ACC15.13+F;2ACC39.10+F;2ACC5A.16+F;2ACC81.F+F;2ACCA1.12+F;2ACCC4.12+F;2ACCE7.18+11;2ACD13.17+18;2ACD44.18+10;2ACD6E.18;2ACD87.18+13;2ACDB4.16+18;2ACDE4.18;2ACDFD.10+8;2ACE17.18+16;2ACE47.16+16;2ACE75.15+18;2ACEA4.16+14;2ACED0.10+8;2ACEEA.17+16;2ACF19.17+16;2ACF48.14+E;2ACF6C.11+16;2ACF95.13+16;2ACFC0.15+E;2ACFE5.17+14;2AD012.17+16;2AD041.14+16;2AD06D.12+10;2AD091.15+16;2AD0BE.17+10;2AD0E7.15+15;2AD113.15+15;2AD13F.16+16;2AD16D.14+16;2AD199.18+15;2AD1C8.17+14;2AD1F5.10+10;2AD217.13+18;2AD244.13+D;2AD266.15+10;2AD28D.17+18;2AD2BE.17+14;2AD2EB.14+15;2AD316.16+17;2AD345.15+15;2AD371.15+C;2AD394.D+13;2AD3B6.18+16;2AD3E6.11+13;2AD40C.D+13;2AD42E.10+13;2AD453.10+13;2AD478.18+13;2AD4A5.15+18;2AD4D4.D+E;2AD4F1.17+13;2AD51D.14+16;2AD549.13+16;2AD574.15+14;2AD59F.12+16;2AD5C9.16+17;2AD5F8.11+11;2AD61C.13+11;2AD642.17+19;2AD674.14+12;2AD69C.18+18;2AD6CE.17+18;2AD6FF.15+18;2AD72E.F+13;2AD752.10+13;2AD777.E+13;2AD79A.10+13;2AD7BF.10+10;2AD7E1.15;2AD7F7.17+14;2AD824.17+17;2AD854.17+16;2AD883.17+10;2AD8AC.15+16;2AD8D9.16+14;2AD905.F+10;2AD926.10+13;2AD94B.10+13;2AD970.15+16;2AD99D.18+13;2AD9CA.10+13;2AD9EF.16+12;2ADA19.10+12;2ADA3D.10+12;2ADA61.17+16;2ADA90.17+13;2ADABC.18+10;2ADAE6.10+12;2ADB0A.10+12;2ADB2E.10+12;2ADB52.10+12;2ADB76.10+12;2ADB9A.10+12;2ADBBE.E+13;2ADBE1.18+17;2ADC12.10+12;2ADC37.17+10;2ADC60.14+C;2ADC82.F+C;2ADC9F.11+11;2ADCC3.F+D;2ADCE1.F+10;2ADD02.C+F;2ADD1F.C+D;2ADD3A.15+12;2ADD63.15+10;2ADD8A.C+C;2ADDA4.10+12;2ADDC8.18+14;2ADDF6.10+12;2ADE1A.16+15;2ADE47.13+9;2ADE65.17+12;2ADE90.14+14;2ADEBA.10+12;2ADEDE.10+12;2ADF02.13+D;2ADF24.E+18;2ADF4C.17+14;2ADF79.16+17;2ADFA8.15+14;2ADFD3.B+12;2ADFF2.18+16;2AE022.15+15;2AE04E.16+16;2AE07C.17+17;2AE0AC.17+15;2AE0DA.10+10;2AE0FC.10+10;2AE11E.10+10;2AE140.10+10;2AE162.10+10;2AE184.18+10
Place names|0|2AB8A2.5;2AB8A8.4;2AB8AD.4;2AB8B2.A;2AB8BD.9;2AB8C7.6;2AB8CE.4;2AB8D3.A;2AB8DE.5;2AB8E4.8;2AB8ED.5;2AB8F3.8;2AB8FC.5;2AB902.A;2AB90D.6;2AB914.A;2AB91F.6;2AB926.8;2AB92F.6;2AB936.A;2AB941.5;2AB947.A;2AB952.5;2AB958.5;2AB95E.A;2AB969.5;2AB96F.5;2AB975.6;2AB97C.4;2AB981.9;2AB98B.A;2AB996.6;2AB99D.5;2AB9A3.A;2AB9AE.A;2AB9B9.3;2AB9BD.A;2AB9C8.8;2AB9D1.A;2AB9DC.A;2AB9E7.A;2AB9F2.A;2AB9FD.3;2ABA01.7;2ABA09.A;2ABA14.A;2ABA1F.A;2ABA2A.A;2ABA35.A;2ABA40.8;2ABA49.9;2ABA53.8;2ABA5C.8;2ABA65.A
Planets and space travel|0|2AAA7A.7;2AAA82.7;2AAA8A.6;2AAA91.5;2AAA97.5;2AAA9D.7;2AAAA5.F;2AAAB5.13;2AAACA.13;2AAAF6.1B;2AAB12.1A;2AAB2E.1A;2AAB4A.1D;2AAB68.1D;2AAB86.15
Characters and professions|0|2A8DA0.4;2A8DA5.4;2A8DAA.4;2A8DAF.4;2A8DB4.4;2A8DB9.4;2A8DBE.4;2A8DC3.4;2A8DC8.4;2A8DCD.4;2A8DD2.4;2A8DD8.6;2A8DDF.7;2A8DE7.6;2A8DEE.8;2A8DF7.5;2A8DFD.7;2A8E05.6;2A8E0C.5
Menus and messages|0|2A9ED9.6;2A9EE1.9;2A9EED.6;2A9EF6.B;2A9F04.7;2A9F0E.7;2A9F16.3;2A9F1A.C+12;2A9F3A.14;2A9F50.7;2A9F59.7;2A9F62.7;2A9F6A.9;2A9F74.9;2A9F7F.5;2A9F87.5;2A9F8F.6;2A9F98.6;2A9FA1.6;2A9FAA.5;2A9FB2.6;2A9FBB.5;2A9FC3.5;2A9FCB.6;2A9FD4.6;2A9FDD.6;2A9FE6.6;2A9FEF.6;2A9FF6.B;2AA002.8;2AA00E.4;2AA016.4;2AA01C.4;2AA022.4;2AA028.4;2AA02E.4;2AA034.B;2AA043.B;2AA052.B;2AA061.B;2AA071.6;2AA078.B;2AA084.13;2AA098.9+F;2AA0B2.5;2AA0BA.4;2AA0C0.5;2AA0C8.4;2AA0D6.3;2AA0DB.4;2AA0E1.4;2AA0E6.15;2AA0FC.9+15;2AA11C.9;2AA127.4;2AA12E.3;2AA133.17;2AA14C.4+F;2AA162.7+D;2AA178.5;2AA17E.18+F;2AA1A8.13+15;2AA1D2.15+16;2AA200.16+15;2AA22E.16+15;2AA25C.18+15;2AA28C.C+F;2AA2AA.C+F;2AA2C8.15;2AA2DE.5;2AA304.16+D;2AA334.13+D;2AA356.E+B;2AA372.10+9;2AA38E.17+E;2AA3B5.7;2AA3BF.6;2AA3C6.6;2AA3CE.6;2AA3D8.4;2AA3E0.4;2AA3E6.8;2AA3F0.8;2AA3FA.8;2AA404.8;2AA40E.8;2AA418.8;2AA422.3;2AA427.3;2AA42E.6;2AA436.5;2AA43C.9;2AA446.8;2AA450.9;2AA45A.9;2AA464.A;2AA470.C+B;2AA48B.5;2AA493.8;2AA49E.8;2AA4A9.8;2AA4B2.3;2AA4B6.2;2AA4BB.2;2AA4C0.2;2AA4C4.2;2AA4C9.11;2AA4DD.D+13;2AA501.4;2AA508.3;2AA50C.15;2AA522.E+B;2AA53E.11;2AA550.4;2AA55E.15;2AA574.14;2AA58A.10;2AA59D.12;2AA5B2.11;2AA5C6.12;2AA5DB.11;2AA5EF.12;2AA604.12;2AA618.7;2AA620.17;2AA639.F+11;2AA65C.C;2AA66A.5;2AA672.6;2AA67B.6;2AA684.6;2AA68C.8;2AA696.3;2AA69B.3;2AA6A0.6;2AA6A8.A;2AA6B4.A;2AA6C0.C;2AA6CE.6;2AA6DE.2;2AA6E2.5;2AA6EC.6;2AA6F4.5;2AA6FA.7;2AA702.6;2AA70A.13;2AA71E.5;2AA724.3;2AA728.11;2AA73A.D;2AA748.11;2AA75A.E+B;2AA776.D+11;2AA796.15+E;2AA7BC.E;2AA7CC.D;2AA7DA.B;2AA7E6.9;2AA7F0.A;2AA7FC.15+B;2AA81F.4;2AA826.4;2AA82D.4;2AA834.4;2AA83A.4;2AA840.4;2AA846.3;2AA84A.B+E;2AA866.E;2AA876.10+9;2AA892.3;2AA896.10+13;2AA8BC.14;2AA8D2.B;2AA8E5.F;2AA8F9.11;2AA90D.A;2AA919.B;2AA927.9;2AA932.B;2AA93F.A;2AA94B.A;2AA957.13;2AA96D.14;2AA983.10;2AA995.15;2AA9AD.17;2AA9C7.15;2AA9DF.16;2AA9F6.4;2AA9FC.5;2AAA02.3;2AAA06.B+12;2AAA26.A+12;2AAA46.18;2AAA60.8+10
Inns and shops|1|2AC0DE.8+10;2AC0F8.8+17;2AC11A.10+1C;2AC148.1C;2AC166.14+12;2AC18E.F+12;2AC1B2.8+10;2AC1CC.8+16;2AC1EC.12+1C;2AC21C.19;2AC236.A+B;2AC24E.13+B;2AC26E.10+4;2AC284.7;2AC28E.16;2AC2A6.14+E;2AC2CA.10+13;2AC2F0.1A;2AC30C.F+1E;2AC33C.13+1C;2AC36E.1C;2AC38C.1C;2AC3AE.8+F;2AC3C8.14+F;2AC3EE.13+17;2AC41A.D+1E;2AC448.13+12;2AC470.14+15;2AC49C.F;2AC4AC.7;2AC4B4.11;2AC4C8.D;2AC4D6.A+F;2AC4F2.16+F;2AC51A.1C;2AC538.12+19;2AC566.12+1C;2AC596.1C;2AC5B4.17;2AC5D0.8+A;2AC5E4.7+20;2AC60E.E+F;2AC62E.9+1D;2AC656.A+12;2AC674.11+19;2AC6A0.7;2AC6A8.5;2AC6AE.4;2AC6B4.8+1C;2AC6DA.18;2AC6F3.20+17;2AC72E.D;2AC73C.1A+1F;2AC778.E+13;2AC79C.13+15;2AC7C6.12+14;2AC7EE.17+1C;2AC824.20;2AC846.1D;2AC864.F;2AC874.D+13;2AC896.E+13;2AC8BA.12+15;2AC8E4.15+14;2AC910.1A+17
Buy, sell, equip|0|2AE1AF.4;2AE1B5.5;2AE1BC.5
Things looked at (short)|1|1FE662.1B+5;1FE686.1A+D;1FE6B1.17+1A;1FE6E6.1C+5;1FE70B.13;1FE721.19;1FE73D.14+13;1FE768.18;1FE783.8+14;1FE7A3.1C;1FE7C2.B+16;1FE7E8.1E+18;1FE820.19;1FE83C.D;1FE84C.1F;1FE86E.1F;1FE890.F;1FE8A2.F;1FE8B4.8+1F;1FE8DD.1E;1FE8FE.1D;1FE91E.11;1FE932.1A+8;1FE958.17+9;1FE97C.1A+1B;1FE9B6.1C+20;1FE9F4.1C;1FEA14.4+1C;1FEA36.13;1FEA4C.A+11;1FEA69.7;1FEA74.15;1FEA8A.1C+1F;1FEACA.18+1A;1FEAFE.A;1FEB0B.1C+19;1FEB43.9;1FEB50.B;1FEB5F.A;1FEB6D.9;1FEB7A.7;1FEB85.B;1FEB93.9;1FEB9D.9;1FEBA7.B;1FEBB3.6;1FEBBB.8;1FEBC4.9;1FEBD0.B;1FEBDF.A;1FEBED.9;1FEBFA.8;1FEC06.9;1FEC13.9;1FEC1D.B;1FEC2A.9;1FEC34.B;1FEC40.9;1FEC4A.6;1FEC51.B;1FEC5D.9;1FEC67.9;1FEC71.8;1FEC7B.B;1FEC8A.9;1FEC97.B;1FECA6.A;1FECB4.9;1FECC0.9;1FECCA.8;1FECD3.9;1FECDD.6;1FECE5.A;1FECF0.A;1FECFD.A;1FED08.9;1FED14.A;1FED1F.A;1FED2B.8;1FED34.B;1FED40.7;1FED48.A;1FED53.A;1FED5E.8;1FED67.7;1FED6F.9;1FED79.8;1FED82.A;1FED8D.8;1FED96.8;1FED9F.8;1FEDA8.A;1FEDB3.8;1FEDBC.A;1FEDC7.5;1FEDCD.8;1FEDD6.B;1FEDE2.9;1FEDEC.6;1FEDF3.A;1FEDFE.8;1FEE07.8;1FEE11.8;1FEE1A.9;1FEE26.13;1FEE3A.6;1FEE41.F;1FEE51.12;1FEE64.E;1FEE73.15;1FEE89.16;1FEEA0.11;1FEEB2.B;1FEEBE.E;1FEECD.15;1FEEE3.14;1FEEF8.10;1FEF09.F;1FEF19.A;1FEF24.D;1FEF32.B;1FEF3E.11;1FEF50.10;1FEF61.D;1FEF6F.14;1FEF84.14;1FEF99.D;1FEFA7.D;1FEFB5.C;1FEFC2.E;1FEFD1.E;1FEFE0.E;1FEFEF.E;1FEFFE.E
Hunters' Guild requests|0|71DCC.F;71DDC.10;71DEE.F;71DFE.F;71E0E.D;71E1C.9;71E26.E;71E36.E;71E46.F
Vehicles|0|6C024.F
The opening's words|1|2AAB9C.1A;2AABB7.1E;2AABD6.15;2AABEC.1E;2AAC0B.12;2AAC1E.16;2AAC35.17;2AAC4D.19;2AAC68.16;2AAC7F.15;2AAC96.1D;2AACB4.10;2AACC5.1F;2AACE5.18;2AACFE.17;2AAD16.9;2AAD21.1A;2AAD3C.7;2AAD44.1A;2AAD5F.1B;2AAD7B.A;2AAD86.1F;2AADA6.18;2AADBF.18;2AADD8.1E;2AADF7.9;2AAE02.11;2AAE14.19;2AAE2E.1C;2AAE4B.1C;2AAE68.17;2AAE81.18;2AAE9B.1D;2AAEB9.20;2AAEDA.7;2AAEE2.1B;2AAEFE.1B;2AAF1A.16;2AAF31.D;2AAF40.17;2AAF58.1C;2AAF75.1F;2AAF95.1A
"""

# The port's own words (port_words.py writes them here): heading|id|words.
PORT_WORDS = """\
Field menu and shops|P8BA9331D|Attack
Field menu and shops|PFCBB60F3|Defense
Field menu and shops|PA87EB75B|Magic def
Field menu and shops|PDA4D03D0|Strength
Field menu and shops|P9763A898|Mental
Field menu and shops|P1878A5D8|Agility
Field menu and shops|P43A80F2F|Dexterity
Field menu and shops|PEC626DC8|Weapon, one hand
Field menu and shops|P4F23606B|Weapon, one hand, wide
Field menu and shops|P96C33718|Weapon, both hands
Field menu and shops|PB2A2629B|Weapon, both hands, wide
Field menu and shops|P798A26D0|Shield
Field menu and shops|PED90E9C4|Headgear
Field menu and shops|P84B84174|Armor
Field menu and shops|P29539674|. In battle: %s
Field menu and shops|P0F7E1B30|For
Field menu and shops|PA4995035|Down
Field menu and shops|PC85B0F08|Par
Field menu and shops|PE19FB9BB|Paralyzed
Field menu and shops|PD47DB42E|Psn
Field menu and shops|P45133928|Poisoned
Field menu and shops|P36C2FDCE|Slp
Field menu and shops|P2972214F|Asleep
Field menu and shops|PD87CA2C0|Seal
Field menu and shops|P0FEB83C1|Sealed
Field menu and shops|P70EB52E5|HP
Field menu and shops|P28F56EE9|TP
Field menu and shops|P7AE26847|LV
Field menu and shops|P1436F39F|MST
Field menu and shops|PB75D3688|EXP
Field menu and shops|P549C27B9|ATK
Field menu and shops|P2F0C9694|DFS
Field menu and shops|P9CE88735|POW
Field menu and shops|P4A398738|MTL
Field menu and shops|P85E4B82F|OK
Field menu and shops|P108524AC|Drop
Field menu and shops|PE036382F|Items
Field menu and shops|PAB77E26E|Techniques
Field menu and shops|PAB6A56BF|Skills
Field menu and shops|PFBA7F597|Equipment
Field menu and shops|P005EF20F|Status
Field menu and shops|P96D3996F|Talk
Field menu and shops|P91333700|Macros
Field menu and shops|PEC508967|Mumble
Field menu and shops|P7C5F00F4|Vehicles
Field menu and shops|PCF80443F|mst
Field menu and shops|PBA1C5C94|Use
Field menu and shops|P69960BB6|Look
Field menu and shops|P1E706C21|Discard
Field menu and shops|PD953AEBA|Use the %s on whom?
Field menu and shops|PA1D7DA9F|Look the %s over.
Field menu and shops|P271110E4|Throw the %s away.
Field menu and shops|PCA15D036|skill
Field menu and shops|P9C73CF49|technique
Field menu and shops|P5B7A8AE1|TP %d/%u
Field menu and shops|P1B2945BB|No skill to use here
Field menu and shops|P9AB1A3F8|No technique to use here
Field menu and shops|P204417A0|%d TP
Field menu and shops|P1FA54467|Whose %ss?
Field menu and shops|P9C0F77A4|Those that can be used outside battle.
Field menu and shops|PBAEFDB69|Use %s on whom?
Field menu and shops|P18E78237|Order
Field menu and shops|PB90ADEB3|The order the party stands in.
Field menu and shops|PEAEFF00F|Each member's profile, techniques and skills.
Field menu and shops|PCFAF0169|Level %u
Field menu and shops|PEC91B562|Age %u
Field menu and shops|PBC1ED0B1|Age ?
Field menu and shops|PACE39749|Experience
Field menu and shops|P3B536F9F|To next level
Field menu and shops|PB2972AE3|Head
Field menu and shops|P21164B06|R hand
Field menu and shops|P305EACAC|L hand
Field menu and shops|P428A1095|Body
Field menu and shops|P1709CAA1|(both hands)
Field menu and shops|PF037C20C|Whose status?
Field menu and shops|P085E6F39|%s: the profile, page 1 of 3.
Field menu and shops|P08770D23|Choose again for the techniques.
Field menu and shops|P326E1CB6|No skills yet
Field menu and shops|PCE6E932F|No techniques yet
Field menu and shops|P95414953|%s: the skills and the uses left, page 3 of 3.
Field menu and shops|PE854C185|Choose again to pick another member.
Field menu and shops|PB8C547C6|%s: the techniques and what each costs, page 2 of 3.
Field menu and shops|P6857410C|Choose again for the skills.
Field menu and shops|PCADA780B|Buy
Field menu and shops|PDE897825|Sell
Field menu and shops|PE50B9F5E|%d x %s: %d meseta in all.
Field menu and shops|P8D007269|Is that OK?
Field menu and shops|P6EA71022|The pack is empty
Field menu and shops|P9A583AF4|Nothing for sale
Field menu and shops|PBE45E90A|Sells for %d mst
Field menu and shops|PDCF47B7B|Cannot be sold
Field menu and shops|PE71225A0|In the pack: %d   Buying %d
Field menu and shops|PD8E4AD6D|In the pack: %d
Field menu and shops|P32B29937|Party
Field menu and shops|PA7C0EBD8|HP %u/%u
Field menu and shops|P3794C319|cannot use
Field menu and shops|PCE42F3DB|wearing it
Field menu and shops|P24254D91|Tech
Field menu and shops|P6AC350E9|Technique
Field menu and shops|PD82E6888|Skill: %s
Field menu and shops|P595DD1F8|Item: %s
Field menu and shops|P3D4856E1|Defend
Field menu and shops|P4881D841|first
Field menu and shops|PABF8D4DD|second
Field menu and shops|P69F9493E|third
Field menu and shops|P4B3E1071|fourth
Field menu and shops|PAC93D31E|fifth
Field menu and shops|P1DBB4005|Macro %c
Field menu and shops|PD7958FC6|Not set
Field menu and shops|P6FD141D6|Skill
Field menu and shops|P1F648006|Item
Field menu and shops|P024E587C|Acts %s
Field menu and shops|PD2958CD1|Macro %c: 1 turn. Choose it to set it up anew.
Field menu and shops|P13479BDA|Macro %c: %d turns. Choose it to set it up anew.
Field menu and shops|P5F77DCE9|Macro %c is not set. Choose it to set it up.
Field menu and shops|PB08318C7|In battle a macro plays its turns in this order.
Field menu and shops|P1AEE6A81|Who acts %s?
Field menu and shops|P797DB4C6|What does %s do?
Field menu and shops|PEB010571|this one
Field menu and shops|P8ABD2C4D|Which technique?
Field menu and shops|P26F85EA0|Which skill?
Field menu and shops|P5A7915EE|Which item?
Field menu and shops|P43CAFB88|Templates
Field menu and shops|PBB02E857|Nothing to put on
Field menu and shops|P74EC0BF9|Atk
Field menu and shops|P2A5E7F2C|Def
Field menu and shops|P47082FD4|Whose equipment?
Field menu and shops|PA6D470A6|%s has nothing else to put on.
Field menu and shops|P2BF5E98E|Left: take something off.
Field menu and shops|PAB32603A|The pack is full: nothing can be taken off.
Field menu and shops|PD484CAFC|Which hand?
Field menu and shops|PA7006E9A|Nothing here.
Field menu and shops|P780CC8CC|Choose it to take it off. Right: the list.
Field menu and shops|P100E9C04|Right: the list.
Field menu and shops|P4D2D5D68|Save
Field menu and shops|P16203207|Message speed
Field menu and shops|P4333FCB0|Battle speed
Field menu and shops|P014251C6|Buttons
Field menu and shops|P4EE1BEAD|Save the game in one of these slots.
Field menu and shops|P5B79CD9B|How fast the words appear when someone speaks.
Field menu and shops|P08445B7D|How fast a battle's messages go by.
Field menu and shops|P60F6DF63|What the A, B and C buttons do.
Field menu and shops|PA67AA5FE|Motavia
Field menu and shops|PE02B66EF|Dezolis
Field menu and shops|P96FD54BF|Rykros
Field menu and shops|P73CDCAEB|Zelan
Field menu and shops|P5DBCA69E|Kuran
Field menu and shops|P9B263934|The Air Castle
Field menu and shops|P8F3184BC|System
Field menu and shops|PB5B99330|%d to %d of %d
Field menu and shops|PD1571F8E|Empty
Field menu and shops|P0483A22F|LV %u
Field menu and shops|P853AB7CF|Fast
Field menu and shops|PEDC18ED8|Slow
Field menu and shops|PA0314A68|%s: %d of 5
Field menu and shops|P61C4D853|Camp menu
Field menu and shops|P35AFCA3B|Cancel
Field menu and shops|P28B19AF7|now
Field menu and shops|P3661C397|Save in which slot?
Field menu and shops|P3C3D2698|Saved in slot %d.
Field menu and shops|PD52EBAAF|Left and Right change it; it is set as you go.
Field menu and shops|PB2740F0C|Choose what A, B and C do.
Field menu and shops|P714CE57B|Left and Right: the other slots.
Field menu and shops|PB3A43630|Yes
Field menu and shops|P61E6BE1A|No
Field menu and shops|P1A1148CB|Starting %s
Battle menus|P360BA433|Strike an enemy with your weapon.
Battle menus|P785BBBFD|Use a technique. Costs TP.
Battle menus|P7FAD3983|Use a skill. Its uses come back with rest.
Battle menus|P909472E9|Use something from the pack, or what you wear.
Battle menus|P1EFF2909|Brace, and take less damage this turn.
Battle menus|PC67C8F52|Command
Battle menus|P089E4D73|Macro
Battle menus|P8D57E66A|Run
Battle menus|P0FE27C62|Choose what each member does.
Battle menus|P330BC192|Play back a plan you have saved.
Battle menus|PB5046167|Try to get away.
Battle menus|P26691DA4|TP %u/%u
Battle menus|PC86BA556|uses left
Battle menus|PC87BBF5A|Equipped.
Battle menus|P8ACAF570|column %d/%d
Battle menus|PDC07C1E0|Land Rover
Battle menus|P3D43DE4E|Ice Digger
Battle menus|PC9481D47|Hydrofoil
Battle menus|PF06BB5ED|Cluster
Battle menus|PB15AEBB7|Graviton
Battle menus|P2DF49E97|Thunder Grid
Battle menus|PC9AE279C|X-Burst
Battle menus|P7CCC78C0|Napalm
Battle menus|PF4D1ACE9|N-Sphere
Battle menus|P4F63BD71|Physical damage to all enemies.
Battle menus|PDB6A4466|Gravity damage to all enemies.
Battle menus|P1B8C05DF|Electric damage to all enemies.
Battle menus|P68D58656|Energy damage to all enemies.
Battle menus|P59507522|Fire damage to all enemies.
Battle menus|P2D1276DB|May destroy all enemies outright.
Battle menus|P56D7D556|Weapons
Battle menus|P26514F15|Fire the main gun.
Battle menus|PD64BE424|Use one of the vehicle's special weapons.
Battle menus|P67029C76|SP
Battle menus|P5A8F5C46|None left.
Battle menus|P38DBEB04|On whom?  %s
Battle menus|PF483D9A0|On whom?
Battle menus|P59049079|Choose a technique.
Battle menus|P7A4F8DD4|Choose a skill.
Battle menus|P2A9CD318|Choose an item.
What techniques, skills and items do|P17C2417B|Fire damage to one enemy.
What techniques, skills and items do|PEE8B31D2|Strong fire damage to one enemy.
What techniques, skills and items do|P165CDF24|Very strong fire damage to one enemy.
What techniques, skills and items do|PD1BE9F8C|Ice damage to one enemy.
What techniques, skills and items do|PC282FC7F|Strong ice damage to one enemy.
What techniques, skills and items do|PF70326D9|Very strong ice damage to one enemy.
What techniques, skills and items do|P610D5476|Light-element damage to one enemy.
What techniques, skills and items do|PA8053905|Strong light-element damage to one enemy.
What techniques, skills and items do|P89DB0713|Very strong light-element damage to one enemy.
What techniques, skills and items do|PE2902698|Wind damage to all enemies (physical).
What techniques, skills and items do|P683F4B9B|Strong wind damage to all enemies (physical).
What techniques, skills and items do|PC6E3C6F5|Very strong wind damage to all enemies (physical).
What techniques, skills and items do|PC5E9201D|Strong gravity damage to all enemies.
What techniques, skills and items do|PA142791B|Very strong gravity damage to all enemies.
What techniques, skills and items do|P19822375|Massive light-element damage to all enemies.
What techniques, skills and items do|P5543BEC7|May instantly destroy all enemies; works best on machines.
What techniques, skills and items do|P0F8C24C0|May instantly defeat one enemy (bio).
What techniques, skills and items do|P194BA6FD|May instantly defeat all enemies (bio).
What techniques, skills and items do|P5694CF6B|May lower all enemies' attack power (bio).
What techniques, skills and items do|PB1EB15C7|May lower all enemies' agility (bio).
What techniques, skills and items do|PB3A8628C|May seal all enemies' techniques (psychic).
What techniques, skills and items do|P723261AA|May put all enemies to sleep (psychic).
What techniques, skills and items do|P92DAEA03|Restores some HP to one ally (not androids).
What techniques, skills and items do|P95ECAEC0|Restores a good amount of HP to one ally (not androids).
What techniques, skills and items do|PBE14E964|Restores a large amount of HP to one ally (not androids).
What techniques, skills and items do|P9BE1830E|Restores some HP to all allies (not androids).
What techniques, skills and items do|PB31C155D|Restores a good amount of HP to all allies (not androids).
What techniques, skills and items do|PB0B9F331|Restores a large amount of HP to all allies (not androids).
What techniques, skills and items do|P60925059|Raises one ally's attack power (not androids).
What techniques, skills and items do|P6015580D|Raises the whole party's agility.
What techniques, skills and items do|P9DEC5EB8|Raises the whole party's defense.
What techniques, skills and items do|P87745511|Makes the whole party resistant to psychic effects.
What techniques, skills and items do|PA5873D88|Cures one ally of poison.
What techniques, skills and items do|PEFACF64E|Cures one ally of paralysis.
What techniques, skills and items do|PD6E04DAC|Revives one fallen ally at 1/4 max HP (not androids).
What techniques, skills and items do|P0AB82EC1|Fully restores one ally, reviving if fallen (not androids).
What techniques, skills and items do|PDBDD60F1|Wakes up all sleeping allies.
What techniques, skills and items do|PB4AB7A3A|Outside battle: warps the party to a visited town.
What techniques, skills and items do|P030A4AE2|Outside battle: warps the party out of the dungeon.
What techniques, skills and items do|PD56AA11A|Powerful weapon strike on one enemy; needs sword or dagger.
What techniques, skills and items do|PD3D3F93B|Light-element strike on one enemy; needs sword or dagger.
What techniques, skills and items do|PFE103540|Powerful weapon strike on one enemy; needs a claw.
What techniques, skills and items do|PA349A164|Very strong energy damage to one enemy.
What techniques, skills and items do|PF9EB9983|Focuses a slasher throw on one enemy for extra damage.
What techniques, skills and items do|P16953621|Weapon attack on all enemies; needs sword or dagger.
What techniques, skills and items do|P319C3389|Weapon attack on all enemies; needs a claw.
What techniques, skills and items do|P31B00D4F|Very strong lightning damage to all enemies.
What techniques, skills and items do|PB15A9243|Very strong holy damage to all enemies.
What techniques, skills and items do|P9DA7B154|Massive energy damage to all enemies.
What techniques, skills and items do|P4A912F8A|Very strong physical damage to all enemies.
What techniques, skills and items do|P2E8F1912|Weapon attack on all enemies; needs an axe.
What techniques, skills and items do|P0FFCEB9C|May instantly destroy one enemy.
What techniques, skills and items do|P27AC549D|May instantly defeat one enemy (bio); needs a dagger.
What techniques, skills and items do|P9597831E|May instantly destroy one enemy (mechanical).
What techniques, skills and items do|P1CCBB99B|May instantly defeat one enemy (bio); needs a slasher.
What techniques, skills and items do|P6BC501A6|May instantly exorcise one enemy.
What techniques, skills and items do|PE218F1E1|May instantly destroy all enemies.
What techniques, skills and items do|P44F4A79E|May lower all enemies' agility (psychic).
What techniques, skills and items do|P121B58AA|May lower all enemies' attack power (psychic).
What techniques, skills and items do|P9DE3A493|May put one enemy to sleep (psychic); needs sword or dagger.
What techniques, skills and items do|P5465DAF6|May put all enemies to sleep (mechanical).
What techniques, skills and items do|PC811DE11|May put all enemies to sleep (psychic); needs a slasher.
What techniques, skills and items do|PB786AA45|May instantly destroy one enemy; needs an axe.
What techniques, skills and items do|P0E7D4265|May put one enemy to sleep (psychic).
What techniques, skills and items do|PB96864B6|Raises the whole party's defense against techniques.
What techniques, skills and items do|PD13A7071|Raises the user's attack power.
What techniques, skills and items do|PAFFDD47B|Restores a large amount of the user's HP.
What techniques, skills and items do|PBB6646FC|Restores a good amount of HP to one ally, androids too.
What techniques, skills and items do|P4E1D1B47|Restores a good amount of HP to all allies, androids too.
What techniques, skills and items do|PE1663FE6|Revives, cures and heals all allies (not androids).
What techniques, skills and items do|P2EB2D37C|Restores TP to all allies.
What techniques, skills and items do|P28961DEA|Slightly raises all allies' dexterity (not androids).
What techniques, skills and items do|P0F9569DE|May instantly defeat one enemy (bio); needs a claw.
What techniques, skills and items do|PAAC3F5F9|Restores about 32 HP to one ally (not androids).
What techniques, skills and items do|P944ECA43|Cancels all enemies' stat changes and protective effects.
What techniques, skills and items do|P163D34CF|Lightning damage to one enemy.
What techniques, skills and items do|P2D42AE0B|Wind damage to one enemy (physical).
What techniques, skills and items do|P933433A9|Restores about 64 HP to all allies (not androids).
What techniques, skills and items do|PB4C35928|Holy damage to all enemies.
What techniques, skills and items do|P8589CB5B|Raises the user's agility (not androids).
What techniques, skills and items do|PAA89A885|Raises the user's attack power (not androids).
What techniques, skills and items do|P9BBDAE5A|Restores about 48 HP to one ally (not androids).
What techniques, skills and items do|P458EA793|Restores about 96 HP to one ally (not androids).
What techniques, skills and items do|P863D7941|Restores about 320 HP to one ally (not androids).
What techniques, skills and items do|P45C2EA3E|Restores about 128 HP to all allies (not androids).
What techniques, skills and items do|P74765E0D|Revives one fallen ally at full HP (not androids).
What techniques, skills and items do|P570A240E|Raises the user's defense.
What techniques, skills and items do|P05407D37|Blasts one enemy with fire damage.
What techniques, skills and items do|P416CB56F|Fully restores one android ally, even if broken down.
What techniques, skills and items do|P28E64DFC|Restores about 11 HP to one ally (not androids).
What techniques, skills and items do|PCD25872D|Restores just 1-2 HP to one ally (not androids).
Side panels|P85ED22CF|Lv %u
Side panels|PBC3E60D1|Poison
Side panels|PD7A2E319|max
Side panels|P27A1C166|%lu to go
Side panels|PF12457D4|MESETA
Side panels|P1C70E0E7|ITEMS  %d/40
Side panels|P7C785E94|+%d more
Macro templates|P45F8FF16|Your own
Macro templates|P4D289F65|Everyone attacks
Macro templates|P94FA0469|Hit all enemies
Macro templates|P500E676E|Hit one enemy
Macro templates|P5783FBA5|Without TP
Macro templates|PBA97377B|Heal
Macro templates|PB10591B9|Revive and heal
Macro templates|P44C2BFEC|Raise the party
Macro templates|P2803E65D|Weaken the enemies
Macro templates|P963C42CA|Everyone guards
Macro templates|P77E76B58|Paladin Blow
Macro templates|P745CC47C|Fire Storm
Macro templates|P6DB5D2A7|Blizzard
Macro templates|PCE387BD9|Conduct Thunder
Macro templates|P10C69665|Grand Cross
Macro templates|P96195C85|Silent Wave
Macro templates|P4CF60E28|Shooting Star
Macro templates|P87575A76|Tri-Blaster
Macro templates|PC4D84BFF|Holocaust
Macro templates|P06200A5E|Black Hole
Macro templates|P7183FCB8|Circuit Breaker
Macro templates|PC13D975E|Purify Light
Macro templates|P4A5E5D96|Lethal Image
Macro templates|P36D50063|Destruction
Macro templates|PFEEF6D55|Everyone attacks with what they carry. Costs nothing.
Macro templates|PBA160786|Each one's best against a group of enemies.
Macro templates|PA8409204|Each one's strongest blow on a single enemy, for a boss.
Macro templates|P15E0D4CD|Skills and plain attacks only: no one spends TP.
Macro templates|P81CB1C67|Everyone who can heal does, whoever is hurt most first.
Macro templates|P8239BE59|One brings back whoever has fallen, the others heal.
Macro templates|P6523E300|Defense, speed, strength: a different one each.
Macro templates|P1747C9D6|Slower, weaker, silenced: a different one each.
Macro templates|P65517F98|Everyone guards for the round.
Macro templates|P6E97795C|A combination: it comes off when no enemy acts between them.
Launcher and Settings|P88667A14|couldn't write %s
Launcher and Settings|PF525FFCC|That file couldn't be read (%s).
Launcher and Settings|PD58D1EE7|That isn't a voice pack: a voice pack is a .zip (or .7z) with voices/scenes/scenes.txt in it.
Launcher and Settings|PD7F3CADE|The voice pack couldn't be installed: %s.
Launcher and Settings|P3DD53DE9|The voice pack was unpacked, but its index names no pages.
Launcher and Settings|PA987C2F5|Keep it
Launcher and Settings|PF62DBD35|The save could not be written
Launcher and Settings|P2316252E|The game hit an error the port can't continue from.\\n\\nA report was saved to:\\n%s\\n\\n%.400s
Launcher and Settings|P519F9071|the game stopped producing frames (hang)
Launcher and Settings|PD4E17222|The game has stopped responding.\\n\\nA report was saved to:\\n%s
Launcher and Settings|PFF30CE14|%s can't be opened: %s
Launcher and Settings|P4991B2CA|%s can't be used: %s.
Launcher and Settings|P039E73B3|%s is not a Phantasy Star IV cartridge this port can play (it's far too big).
Launcher and Settings|P1595748F|%s is not a Phantasy Star IV cartridge this port can play.\\n\\nIt needs one of two exact ROMs: Phantasy Star IV (USA), or the Japanese original, Phantasy Star: Sennenki no Owari ni. A raw dump (.bin, .md, .gen) or an .smd. Other releases and modified (hacked or translated) ROMs won't work.\\n\\n(%u bytes, SHA-256 %.16s...)
Launcher and Settings|P879ADBB6|%s is %s, but this build of the port carries only the program for %s.
Launcher and Settings|PEBED028C|Choose your copy of the Japanese original, Phantasy Star: Sennenki no Owari ni (.bin, .md, .gen or .smd, or the .zip or .7z it came in). It's checked, then kept beside your other one, with saves of its own:\\n%srom/psiv-jp.bin
Launcher and Settings|P9CA7CB78|Choose your copy of Phantasy Star IV (USA) (.bin, .md, .gen or .smd, or the .zip or .7z it came in). It's checked, then kept beside your other one, with saves of its own:\\n%srom/psiv.bin
Launcher and Settings|P9645366A|Welcome! This port plays your own copy of Phantasy Star IV, the Mega Drive / Genesis cartridge (the USA one, or the Japanese original), and ships none of the game.\\n\\nChoose your ROM file next (.bin, .md, .gen or .smd, or the .zip or .7z it came in). It's checked, then kept here with your saves:\\n%srom/psiv.bin\\n\\nYou can also put the file in that folder before starting the game.
Launcher and Settings|P996434F2|Mega Drive / Genesis ROM
Launcher and Settings|P1ED50FEB|All files
Launcher and Settings|P28D21A5E|A file picker couldn't open (%s).\\n\\nPut your ROM file in this folder and start the game again:\\n%s
Launcher and Settings|P9F713DD2|That file
Launcher and Settings|PB3BC3F62|That file is %s: a patched ROM. Choose Phantasy Star IV (USA). Then add the patch in Mods > Translations, and the port makes it.
Launcher and Settings|P6C075627|That file is %s. Choose %s.
Launcher and Settings|PF891319B|the Japanese original, Phantasy Star: Sennenki no Owari ni
Launcher and Settings|P0B9C34BC|Phantasy Star IV (USA)
Launcher and Settings|P88FCBE8C|DXIL
Launcher and Settings|PCFF0625E|DXBC
Launcher and Settings|PBF98B0B1|No going back in the Boss Arena
Launcher and Settings|P35113731|Nothing to go back to yet
Launcher and Settings|P5CE78BFF|Rewind is off (Settings, Game)
Launcher and Settings|P6969D0A3|Auto-advance: %s
Launcher and Settings|P390CC1F1|Not in the Bonus Modes
Launcher and Settings|P2B0CAF77|Random battles: %s
Launcher and Settings|P7A5DAA0A|Back %d seconds
Launcher and Settings|P9EC4C750|Auto-saved
Launcher and Settings|PD684D5AF|Boss Arena: gathering the bosses from your ROM
Launcher and Settings|P4634807B|%d of %d  -  once only, then kept
Launcher and Settings|P9537DC10|Phantasy Star IV - battle depth: %s, fog: %s
Launcher and Settings|P29805D44|Phantasy Star IV - Classic mode: additions are off (Esc > Settings > Mode)
Launcher and Settings|P534E7732|Mode
Launcher and Settings|PA8FA0ED7|Enhanced
Launcher and Settings|P7B47B1F3|Classic
Launcher and Settings|P9CC7CDC0|Classic turns every addition off: the original game, unchanged.
Launcher and Settings|P3E142D5E|Text
Launcher and Settings|PEC834CEA|Modern
Launcher and Settings|P2864B8A9|Modern bold
Launcher and Settings|PA2FE7692|Original
Launcher and Settings|P9D1A95F2|Dialogue and the game's windows in a modern font at full resolution, the same in bold, or the game's own pixel font.
Launcher and Settings|PA42017AF|Menu font
Launcher and Settings|P96BBF648|The game's own
Launcher and Settings|PEA6F712C|The port's own menus -- this one, the battle and field menus, the party bar -- in the modern font, or in the game's own letters, read from your ROM.
Launcher and Settings|P22F32C47|Text roll-in
Launcher and Settings|P60E47DF0|On
Launcher and Settings|P0DC6B4AA|Off
Launcher and Settings|P03B9C01F|Modern text: the dialogue's letters rise into place and fade in as they are typed. Off: they simply appear.
Launcher and Settings|P00C6075A|Menu
Launcher and Settings|PA20B2CCB|The field menu on the whole screen (the main menu and equipment so far), or the game's own windows.
Launcher and Settings|PB6B96758|Group items
Launcher and Settings|P1D67DCB5|In the modern menus (camp and battle), one row for each kind of item, with how many you carry. The pack itself is the game's: 40 items, one a slot.
Launcher and Settings|P58BE1AC3|Follow the party
Launcher and Settings|PBDFD6807|The game's way
Launcher and Settings|PE6BC29BF|Whoever comes back to the party gets their old turn in each macro again, and ready-made macros are made anew for the new party. The game's way: a plain Attack at the end of every macro.
Launcher and Settings|P770A502F|Auto save
Launcher and Settings|P777609B8|Saves for you as you go, each time you come to a new place: a save of its own, for the launcher's Continue and Load game. Your own saves are never touched.
Launcher and Settings|P9B36B48A|Save in dungeons
Launcher and Settings|P0289BDE1|The game's own Save works underground too, but for a few places. Save with care: the game forbids this so a worn-out party isn't left with no way out.
Launcher and Settings|P09525CCE|Rewind
Launcher and Settings|PBDC08826|Backspace or the left shoulder goes back about ten seconds: a fade to white and back. Held, it opens a menu of how far back to go, with a picture of each moment.
Launcher and Settings|P7B1348E4|This menu
Launcher and Settings|P8806E728|Music plays on
Launcher and Settings|P47B4C825|Pauses the game
Launcher and Settings|P201B8AED|With this menu up the game goes on under it, its music with it; nothing you press reaches it. Or the game and its sound stop. The Boss Arena and Wave Mode always stop: their fights are timed.
Launcher and Settings|PB8450035|Journal notes
Launcher and Settings|P2447DD17|A note in the corner when the story moves on. The Journal, in this menu, says what to do next.
Launcher and Settings|PA1B99065|World map
Launcher and Settings|PE8D357A8|Explored
Launcher and Settings|PF0408340|Everything
Launcher and Settings|P61F94968|A map of Motavia, Dezolis and Rykros as you walk them: a small one in the corner, the whole map on M, R3 or a tap on the small one. Explored shows only where you have been. Click a place and the party walks there.
Launcher and Settings|P3D2ACA78|Fullscreen
Launcher and Settings|PF576D3A0|Fill the screen. F11 switches it too.
Launcher and Settings|P3651A716|Widescreen
Launcher and Settings|PBA25B0B6|Natural
Launcher and Settings|P95245661|Side panels
Launcher and Settings|P7DA4A646|Natural: more of the world on either side. Side panels: the party's cards in the margins while exploring. Battles are wide either way.
Launcher and Settings|PA481F0DB|Wide shape
Launcher and Settings|PDB591F44|16:9 fits most screens. 16:10 fills a Steam Deck and many other handhelds and laptops. 21:9 is for an ultrawide monitor: still more of the world on either side, and wider battles.
Launcher and Settings|P21659476|Pixel shape
Launcher and Settings|PFAC98C66|Square
Launcher and Settings|P77EDCCA6|4:3 TV
Launcher and Settings|P6F42B6F3|4:3 TV: the slightly narrow pixels the console showed on a television.
Launcher and Settings|PC6F1B7E9|Smoothing
Launcher and Settings|P7477A3D5|Soft
Launcher and Settings|P77DF6BB3|Scale2x
Launcher and Settings|P459A9328|Off keeps every pixel sharp. Soft blends them where the picture is scaled. Scale2x smooths the whole picture, its edges, curves and outlines, and stays crisp, with no blur.
Launcher and Settings|PB17ED60F|V-Sync
Launcher and Settings|P2063D3FA|On: each picture waits for the display, so it never tears. Off: the game keeps its own time.
Launcher and Settings|PD13A1B31|Map motion
Launcher and Settings|P4A02D9CF|Smooth
Launcher and Settings|P60CA3936|Smooth: on a display faster than 60 Hz the map glides on between the game's own pictures as the party walks. An experiment.
Launcher and Settings|PD63556B0|Water
Launcher and Settings|P7EC4C3D0|The sea, rivers and pools come alive as you walk: ripples, moving light, glints and foam on the shore.
Launcher and Settings|PBDDF52F2|Trees
Launcher and Settings|P58A82E39|Trees sway in the breeze, more at their tops, with light flickering through the leaves.
Launcher and Settings|PD3DFD292|Menu transitions
Launcher and Settings|PA5B8C207|Plain
Launcher and Settings|PC398D1E4|Dramatic
Launcher and Settings|PE0792932|Dramatic: the launcher opens on a montage of the story, and a save you start dives down its planet's map to where it was made. Any button skips them.
Launcher and Settings|PA8519049|Menu particles
Launcher and Settings|P95DD8483|Motes
Launcher and Settings|P7B041120|Streaks
Launcher and Settings|P69FE54B5|Embers
Launcher and Settings|P3F1B30E1|Lights flying across the sky behind the launcher's menus: drifting motes, shooting streaks or rising embers. An experiment.
Launcher and Settings|P8545FA92|Menu highlight
Launcher and Settings|P730B30C6|Gold bar
Launcher and Settings|PD8D9E45D|Glowing box
Launcher and Settings|P8465E444|The launcher's highlighted choice: the gold bar, or a framed box with glowing words, lights running round it and sparks flying off. An experiment: the main menu only so far.
Launcher and Settings|P74F576AF|Volume
Launcher and Settings|PD151EC4B|Everything together: the music, the sound effects and the voices.
Launcher and Settings|P9E94B6FE|Music volume
Launcher and Settings|P1832AE54|The music on its own: the game's songs, on either chip, or your own files.
Launcher and Settings|PFF5A0A99|Effects volume
Launcher and Settings|P6D21DD87|The sound effects on their own: the game's, the port's or yours, and the rain and thunder in battles.
Launcher and Settings|PD28723A5|Voice volume
Launcher and Settings|P993A8BF7|The voices on their own: the party in battle, and the voiced scenes.
Launcher and Settings|P584A1D74|Music
Launcher and Settings|P2F505A7C|Original chip
Launcher and Settings|P4EC271B6|Algol
Launcher and Settings|P6D1E26F0|Proto Algol
Launcher and Settings|PA837862D|Algol: the chip remastered, the game's own instruments and drums, clean and in stereo. Proto Algol: the first Algol, the same songs on new instruments of its own.
Launcher and Settings|P70A93B0E|Battle voices
Launcher and Settings|PE5432382|The party shout as they attack, grunt when hit, draw breath as they cast, once the voice pack is added (Mods > Audio). Your own go in the voices folder.
Launcher and Settings|PBA62F01A|Scene voices
Launcher and Settings|P1E58535D|The story scenes spoken aloud, once the voice pack is added (Mods > Audio). Off: the scenes are read, as ever.
Launcher and Settings|P00CA6C8D|Music pack
Launcher and Settings|PCF5D5BB1|A music pack (Mods > Audio adds one), or audio files of your own, in the music folder: they play in place of the game's songs.
Launcher and Settings|PD40BA662|Sound effects
Launcher and Settings|PADECB57C|What plays the game's own sound effects. Original: the chip. Algol: the chip remastered: clean, in stereo, with room around them.
Launcher and Settings|P0C84A68A|Modern sounds
Launcher and Settings|P716C31CF|Use modern sounds that are available: a new sound in place of the game's, for the effects that have one (and your own, from the sfx folder). The rest play as chosen above.
Launcher and Settings|P60BD458B|Menus
Launcher and Settings|P44E61DEF|Full names, descriptions and a party bar with portraits, or the game's own windows.
Launcher and Settings|PE764A454|Party cards
Launcher and Settings|PE9DD1FED|Blue
Launcher and Settings|P29092FFA|Portrait
Launcher and Settings|P39E457EC|The party's cards in the modern battle menus. Blue: like the other windows. Portrait: each in the color behind their portrait, the picture fading into it.
Launcher and Settings|PD070218A|Depth
Launcher and Settings|P71B0B5D8|Subtle
Launcher and Settings|P0DAD409A|Strong
Launcher and Settings|PB85860AB|Battles drawn as layers at different depths under a gently moving camera. F9 switches it too.
Launcher and Settings|P047E09DF|Fog
Launcher and Settings|P8AD2F8CF|Light
Launcher and Settings|PB9D577E0|Heavy
Launcher and Settings|PEA1A1213|Drifting mist between the enemies and the party. F8 switches it too.
Launcher and Settings|PE74C7B6E|Camera
Launcher and Settings|PF2A81B00|When an enemy attacks someone, the view turns to face them: the party slides along instead of overlapping. Off: the one in the action steps forward and the rest step back.
Launcher and Settings|P015825B7|Opening
Launcher and Settings|PB1B71BC7|Close-up
Launcher and Settings|P0100953C|A battle opens on a close-up of the enemies, in a flash, then the view draws back to the party.
Launcher and Settings|PDF07621A|Encounter
Launcher and Settings|P3A0F39AE|Shatter
Launcher and Settings|P712F5A8A|Slash
Launcher and Settings|P3EBC0FE4|Swirl
Launcher and Settings|P9273E234|An experiment: how the field gives way to a random battle. The game's own white bars, or the picture breaking like glass, cut apart by three slashes, or winding into its middle.
Launcher and Settings|P76AB102A|Strike zoom
Launcher and Settings|P48ABC20F|An experiment: when one of the party goes up to an enemy to strike it, the view cuts in close on them, and back.
Launcher and Settings|P36249375|Party moves
Launcher and Settings|PD153319C|Whoever goes up to an enemy to strike is seen going there and coming back, each in their own way, and everyone standing breathes. Turns take no longer. Needs the Modern menus.
Launcher and Settings|PE20CF4F6|Shadows
Launcher and Settings|P63B11770|The shadows under enemies and whoever goes up to strike them. Original: solid black, as the game draws them. Soft: see-through, with a soft edge.
Launcher and Settings|PFB21576C|Backdrops
Launcher and Settings|P8B242DB1|New
Launcher and Settings|P3D9F8080|New backdrops, moving and drawn to every edge of the view, for a few special battles -- the ones at sea, for one. The game's own everywhere else.
Launcher and Settings|P4A3C74ED|3D backdrops
Launcher and Settings|P7F04A2F7|Places rebuilt in 3D, in the game's own size of pixel. Near and far parts move apart with the view; a shiny floor mirrors who stands on it. So far: the Bio-Plant and rooms like it, Dezolis and Rykros.
Launcher and Settings|P66EAB633|Weather
Launcher and Settings|PED0DC96E|Rain and storms on Motavia, snow on Dezolis, mist clouds on Rykros, debris in space. Heavy: more of it.
Launcher and Settings|P592FDD05|Effects
Launcher and Settings|P7FA5FF5C|Full
Launcher and Settings|P424DD6C1|Attacks and techniques light the scene: sparks, flashes, embers and lens flares.
Launcher and Settings|P47421D01|Diagonal walking
Launcher and Settings|PD28B20BF|Hold two directions to walk diagonally, a step at a time. Doors, exits and people are still met straight on.
Launcher and Settings|PEDFE2235|Click to walk
Launcher and Settings|PBDF61F99|Click or tap the field to walk there, or a person or a chest to talk or open it. Battle menus take clicks too.
Launcher and Settings|PFD3D22D4|Rumble
Launcher and Settings|P58DE2772|Normal
Launcher and Settings|P1AEAD282|Blows landing, critical hits, enemies destroyed and the field's big moments, on a gamepad or a phone's motor.
Launcher and Settings|PD2BAD836|Touch buttons: size
Launcher and Settings|P2369F5B3|How large the on-screen buttons are, on a touch screen. 100% is the usual size.
Launcher and Settings|P6C4A2C6C|Touch buttons: opacity
Launcher and Settings|P05E4BC1D|How strongly the on-screen buttons are drawn over the game. 100% is the usual; at 0% they can't be seen and still work.
Launcher and Settings|PE9A9B72D|Touch buttons: arrange
Launcher and Settings|P8E1A0933|Drag the d-pad, A B C, Start and the menu button to where your thumbs want them. Reset puts them back.
Launcher and Settings|P8D11EE47|Infinite HP
Launcher and Settings|PEBEBA14F|Everyone's HP stays full. (One blow bigger than all of someone's HP still fells them.)
Launcher and Settings|P44CC586B|Infinite TP
Launcher and Settings|P73CAF5B8|Everyone's TP stays full: techniques as often as you like.
Launcher and Settings|PFDE1727E|No random battles
Launcher and Settings|P32D07AAE|Walk anywhere without random battles. The story's own battles and bosses still happen.
Launcher and Settings|P1EF3B615|Half the random battles
Launcher and Settings|P57EF6FF9|Random battles come half as often. The story's own battles and bosses still happen.
Launcher and Settings|P8047FE26|Max meseta
Launcher and Settings|P8A5B404C|Your meseta stays at 999,999: buy anything.
Launcher and Settings|P8E464C28|Double
Launcher and Settings|P282A2B5E|Quadruple
Launcher and Settings|PEB6C8763|More experience from every battle won.
Launcher and Settings|P1A79326F|Meseta from battles
Launcher and Settings|PFA234BA8|More meseta from every battle won.
Launcher and Settings|PB3F9206D|Enemies at 1 HP
Launcher and Settings|P7F7D4103|Every enemy falls to a single blow, bosses too.
Launcher and Settings|PC2762327|Game
Launcher and Settings|P9755506F|Classic or Enhanced, and the text.
Launcher and Settings|P5A05D9B5|Display
Launcher and Settings|P41224C1E|Fullscreen, widescreen, and how the pixels are drawn.
Launcher and Settings|PB3CA9A34|Sound
Launcher and Settings|PCF8290CC|How loud the music, the sound effects and the voices are, and what plays them.
Launcher and Settings|P7C42D3AC|Battles
Launcher and Settings|P1A5458AC|The battle menus, and what's drawn over battles.
Launcher and Settings|PF6F22637|Controls
Launcher and Settings|PC57EAC78|Walking, clicks and taps, rumble, and the on-screen buttons.
Launcher and Settings|P2BC5074D|Cheats
Launcher and Settings|P8141EC70|Make the game easier. All off unless you turn them on.
Launcher and Settings|PE7BDF9A7|What each button and key does, and yours to change.
Launcher and Settings|P15C8D67A|CRT-GDV-Mini
Launcher and Settings|P8A72A420|CRT-GDV-Mini adds scanlines, a phosphor mask and CRT-style horizontal blending. The port's menus stay sharp.
Launcher and Settings|P454D1D8A|Resume
Launcher and Settings|PF49201A6|Go back 10 seconds
Launcher and Settings|P2EDB7F18|Journal
Launcher and Settings|P4B058728|Settings
Launcher and Settings|P4BF0398B|Return to menu
Launcher and Settings|P249131F0|Quit game
Launcher and Settings|P756008E4|Bonus
Launcher and Settings|PA2296E24|Go back: off in the Arena
Launcher and Settings|P09593004|Off in Classic mode. Set Mode to Enhanced, on the Game page, to use it.
Launcher and Settings|P2BB9694D|Off while an edition plays: it goes with the USA script's words and names, and theirs are their own. Switch it off in Mods > Translations to use this.
Launcher and Settings|P6F4AD9CB|In their game: the party's finer portraits in dialogue. Their words stay as their game draws them, in its own letters.
Launcher and Settings|PAB43D664|Continue
Launcher and Settings|P56A06349|Load game
Launcher and Settings|PF9A39ABF|Start game
Launcher and Settings|P5D4E86F0|Mods
Launcher and Settings|PC7B3D356|Quit
Launcher and Settings|P16663E2F|Chip
Launcher and Settings|P801D25A3|one enemy
Launcher and Settings|P1D43ECD4|all enemies
Launcher and Settings|P9BA42C97|the user
Launcher and Settings|P81ECD004|one human ally
Launcher and Settings|PD5409375|all human allies
Launcher and Settings|P540A6564|one android
Launcher and Settings|P223B3078|all androids
Launcher and Settings|PF4048B4F|one ally
Launcher and Settings|PBCDE2917|the whole party
Launcher and Settings|P17278DB5|Energy
Launcher and Settings|P0ED762F9|Fire
Launcher and Settings|P052D43E5|Gravity
Launcher and Settings|PD56D2320|Ice
Launcher and Settings|P3AF2AA4F|Holy
Launcher and Settings|P6299D5A5|Lightning
Launcher and Settings|PB5D3D8F2|Holy-word
Launcher and Settings|PDA089512|Brose 
Launcher and Settings|PC0D16DF1|Bio
Launcher and Settings|P5AFB5544|Psychic
Launcher and Settings|P0D21B612|Mechanical
Launcher and Settings|P51929FA9|Efess 
Launcher and Settings|P0AAB23B7|Death 
Launcher and Settings|P93D3D7F7|, power %d
Launcher and Settings|PE1E2D03B|%s%sdamage to %s%s
Launcher and Settings|P54583F57|%s%sinstant death to %s
Launcher and Settings|PB17F84F7|Lowers the attack of %s
Launcher and Settings|P53EDDEA7|Lowers the defense of %s
Launcher and Settings|PD4097824|Lowers the agility of %s
Launcher and Settings|P2D12E395|Puts %s to sleep
Launcher and Settings|P92C3683E|Seals the techniques of %s
Launcher and Settings|PA8D5691A|Raises the attack of %s
Launcher and Settings|P4658A61C|Raises the defense of %s
Launcher and Settings|P330FC1F6|Raises the technique defense of %s
Launcher and Settings|PAF1CF50F|Raises the agility of %s
Launcher and Settings|P91AAA248|Raises the elemental resistance of %s
Launcher and Settings|PD10E0186|Wakes %s
Launcher and Settings|PE2B8C5A8|Heals %s%s
Launcher and Settings|PA804D4A9|Cures poison: %s
Launcher and Settings|P4D73228D|Cures paralysis: %s
Launcher and Settings|P9C98FE2B|Revives %s
Launcher and Settings|P146A1AF4|Fully heals %s
Launcher and Settings|P41F61952|Poisons %s
Launcher and Settings|P609737B6|Paralyzes %s
Launcher and Settings|P955EBDD4|Destroys an android: %s
Launcher and Settings|P2772B72B|Lowers the dexterity of %s
Launcher and Settings|P4E5688F8|Raises the dexterity of %s
Launcher and Settings|P4E17FEA9|Undoes stat boosts and drops on %s
Launcher and Settings|P61F40C38|Raises every stat of %s
Launcher and Settings|PA8D6D54B|Used on %s
Launcher and Settings|P8A720276|A normal attack on one enemy
Launcher and Settings|P8645468A|Guards for the round: less damage taken
Launcher and Settings|PCE364AF8|; needs a weapon
Launcher and Settings|P2A84F897|%d use%s
Launcher and Settings|PA99A7C86|being worn
Launcher and Settings|P3D1C8AF6|Pick another letter to copy %c to
Launcher and Settings|P7D679E8F|%c-Macro copied to %c
Launcher and Settings|P85968593|Nothing to copy: this macro is empty
Launcher and Settings|PC5DCDABF|Macro cleared
Launcher and Settings|P0F43DA27|Set %d is in, made to fit your party
Launcher and Settings|P826B5E85|Template %d loaded
Launcher and Settings|P11113F75|Saved as set %d
Launcher and Settings|P7D762C1B|Saved as template %d
Launcher and Settings|P22173C3D|clear %d %u %31s %u
Launcher and Settings|PF2C39974|Translation read again: %d lines
Launcher and Settings|PF0EF566C|The mod's sprites read again
Launcher and Settings|PED833AFA|Your takes read again
Launcher and Settings|P5901BCAD|Translations
Launcher and Settings|P3391C15E|Visuals
Launcher and Settings|P88971439|Audio
Launcher and Settings|PDF71CA29|Misc
Launcher and Settings|P33E69694|Where does %s go?\\n\\nIt holds nothing the launcher knows the section of (a translation, sprites, a face for the game's letters, sounds). Choose one; it can be moved later in its mod.txt (type = ...).
Launcher and Settings|P0F36D55E|\\n\\n%s is off now: one translation at a time.
Launcher and Settings|PF2B75A75|\\n\\nMods are off in Classic: set Mode to Enhanced to see it.
Launcher and Settings|P7F9A71B2|\\n\\nIt shows with Text: Modern (Settings).
Launcher and Settings|P2782C905|\\n\\nIt's for the USA cartridge: switch Start game to USA to see it.
Launcher and Settings|P7ADF0114|: %d line%s
Launcher and Settings|PF1787BB7|: %d sprite file%s
Launcher and Settings|PC118DA2C|: %d face%s for the game's letters
Launcher and Settings|P6588C132|%s %s%s, in %s.%s%s
Launcher and Settings|P877553A8|%s makes the %s, but it couldn't be written to:\\n%s
Launcher and Settings|P3E43AA08|Its mod couldn't be written to %s.
Launcher and Settings|P9899E99B|is installed and on
Launcher and Settings|P10A1B65D|\\n\\nStart game plays it: their whole game, with its own saves. The port's additions work in it, with their names in the modern menus; their words keep their own letters, and the scene voices and journal notes, made for the USA script, stay off.\\n\\nTheirs: yours to play, not to share.
Launcher and Settings|P88F3C535|Translation patches are made for Phantasy Star IV (USA). Install that ROM first: Start game asks for it (with both, its row switches between them).
Launcher and Settings|PF36BE704|The pack couldn't be written to %s.
Launcher and Settings|P394E3026|\\n\\n%s\\n\\nIts translators' words: yours to play, not to share.
Launcher and Settings|P31B1B957|is made from the patch and on
Launcher and Settings|P7E6DC7B3|There's nothing in it the launcher can add: a translation pack (a .txt made with the translators' tools), a fan translation's patch (.ips, .bps), sprite files (.spr), a music pack or the voice pack.
Launcher and Settings|P11E700A2|%s\\n\\nThis isn't a translation: a pack (.txt, .zip or .7z) or a fan translation's patch (.ips, .bps).
Launcher and Settings|PEEBEC3E1|%s couldn't be put in %s (%s).
Launcher and Settings|P7C77CDBC|is updated and on
Launcher and Settings|P37A7C942|is in and on
Launcher and Settings|P2DB98981|The music pack holds a file too big to unpack (over 1 GB).
Launcher and Settings|P020A887C|There isn't the memory free to unpack the music pack.
Launcher and Settings|P4D6DD548|The music pack couldn't be put in %s (%s).
Launcher and Settings|P03CB25D3|The music pack is in and on: %d of the game's songs play from it.%s
Launcher and Settings|P8CD1A9E0|\\n\\nMods are off in Classic: set Mode to Enhanced to hear it.
Launcher and Settings|P92EAC6A6|Your takes are in (voices/takes/%s): %d page%s of the story in your voice, %d take%s in battle.\\n\\nThey play where you have a line, the voice pack's placeholders elsewhere. Scene voices and Battle voices, here, switch them off and on.%s
Launcher and Settings|PD99ED59D|\\n\\nMods are off in Classic: set Mode to Enhanced to hear them.
Launcher and Settings|P0C5E482D|The voice pack is in and on: %d page%s of the story voiced%s.\\n\\nBattle voices and Scene voices, here, switch them off and on.%s
Launcher and Settings|P8BB58CB1|, and the party's voices in battle
Launcher and Settings|P10A3E51F|The opening film holds a file too big to unpack (over 1 GB).
Launcher and Settings|P9FF95A12|There isn't the memory free to unpack the opening film.
Launcher and Settings|P581CA4EE|The opening film couldn't be put in %s (%s).
Launcher and Settings|P568FF4E6|The opening film is in. Start game asks for the Original title or the Cinematic opening, and the title screen plays it when left alone for 30 seconds.%s
Launcher and Settings|P64C381B1|A translation (.zip, .7z, .txt, .ips, .bps)
Launcher and Settings|P0D4306DA|A music pack or the voice pack (.zip, .7z)
Launcher and Settings|P22284CA3|A mod (.zip, .7z)
Launcher and Settings|P26D4891A|A mod (.zip, .7z, .txt, .ips, .bps)
Launcher and Settings|PB3DBC9BD|A file picker couldn't open (%s).
Launcher and Settings|P8CAD163E|That file can't be read: %s
Launcher and Settings|PD08BBE49|PATCH
Launcher and Settings|P07786E3F|BPS1
Launcher and Settings|P6F9F3A68|Delete %s?\\n\\nIts folder goes from the mods folder, and the game it made:\\n%s\\n%s\\n\\nIts saves stay. It can't be undone.
Launcher and Settings|PC82C7546|Delete %s?\\n\\nIts folder goes from the mods folder, with everything in it:\\n%s\\n\\nIt can't be undone.
Launcher and Settings|P5797EA6A|Delete
Launcher and Settings|PADA55C3C|Some of %s couldn't be removed (%d file%s): it may be open elsewhere.\\n%s
Launcher and Settings|PFFA01FAC|Delete the music pack?\\n\\nThe music folder's songs go (%d of the game's songs, and music.ini):\\n%s\\n\\nIt can't be undone.
Launcher and Settings|P8376BEB5|Delete the voice pack?\\n\\nIts files go: the story's voices and the party's in battle:\\n%s\\n\\nVoices and takes of your own (voices, voices/takes) stay. It can't be undone.
Launcher and Settings|P1F8AEF91|The launcher now opens with %s
Launcher and Settings|P5E9E4332|%02X.wav
Launcher and Settings|P7C78F328|Five is the most a party can have
Launcher and Settings|PB6F942EC|Pick at least one
Launcher and Settings|P7F2C2A34|Move
Launcher and Settings|P9CC409FB|Talk, check, OK
Launcher and Settings|P433B2348|Cancel, back
Launcher and Settings|PE770720F|The game's menu
Launcher and Settings|P0AE8097F|Start
Launcher and Settings|P5A3C32FE|Fast forward (hold)
Launcher and Settings|P22B9D7EE|Auto-advance voiced scenes
Launcher and Settings|PDAE1E476|Random battles off / on
Launcher and Settings|PE6379E41|Move up
Launcher and Settings|P2B87FAA8|Move down
Launcher and Settings|P1DAB72ED|Move left
Launcher and Settings|P7537C526|Move right
Launcher and Settings|PEDCCACB3|%s needs that key: another one.
Launcher and Settings|PE0787087|%s: %s. %s has %s now.
Launcher and Settings|PCA1A4F2D|%s: %s. %s has none now.
Launcher and Settings|P3E0BA232|%s needs that button: another one.
Launcher and Settings|P5E6BFF03|%s: no key now.
Launcher and Settings|P73441D2E|%s: no button now.
Launcher and Settings|P0AA819BE|Every key and button is back as it was at first.
Launcher and Settings|P73F0599A|Left as it was.
Launcher and Settings|P8C2ACFCF|F10, F11 and F12 keep their own jobs: another key.
Launcher and Settings|PAC457C1A|The D-pad always moves: another button.
Launcher and Settings|PD9FA10FF|Nothing pressed: left as it was.
Launcher and Settings|P630F9FE7|Copy cancelled
Launcher and Settings|PA1880735|%s: ready-made macros
Launcher and Settings|P8FEC8833|Your macros
Launcher and Settings|PF4051B5C|Put mine back
Launcher and Settings|P3638C38F|Fill %c to %c
Launcher and Settings|P14CBF22C|Fill %c
Launcher and Settings|P87368EA1|%c is now %s
Launcher and Settings|P6DC81A58|They are in. Put mine back undoes it.
Launcher and Settings|PEFDE4A0C|Your macros are as they were
Launcher and Settings|PC2954BC2|Back
Launcher and Settings|PB663D53B|Cross
Launcher and Settings|P812746A9|Circle
Launcher and Settings|PE58886A5|Triangle
Launcher and Settings|PFA865442|LB / RB
Launcher and Settings|P638CBE65|Tap a picture to go back there%sTap outside to stay
Launcher and Settings|P1F571DFC|Choose%s%s go back there%s%s stay
Launcher and Settings|PBB754C9B|Arrows choose%sEnter go back there%sEsc stay
Launcher and Settings|PAFF863AD|Enter
Launcher and Settings|PB573E0AF|Tap the arrows to scroll
Launcher and Settings|P3CDF233D|Tap the box for a hint
Launcher and Settings|PC8207348|Up / Down scroll
Launcher and Settings|P86C692F5|Up / Down choose, %s hint
Launcher and Settings|P5B5A6D8A|%s hint
Launcher and Settings|PD55485A3|Tap a page's name%s%s%sTap outside to go back
Launcher and Settings|PF498B79B|%s page%s%s%s%s back
Launcher and Settings|P845040BE|Left / Right page%s%s%sEsc back
Launcher and Settings|P331D10C6|Press the new key%sEsc leaves it as it was
Launcher and Settings|P50E9C729|Press the new button%sBack leaves it as it was
Launcher and Settings|P33EFC73D|Tap a key or button to change it%sTap outside to go back
Launcher and Settings|PD70E6FB8|Choose%s%s change%s%s clear%s%s back
Launcher and Settings|P13A63CB3|Choose%s%s change%s%s back
Launcher and Settings|PA0C33782|Arrows choose%sEnter change%sDel clear%sEsc back
Launcher and Settings|P18020DFE|Arrows choose%sEnter change%sEsc back
Launcher and Settings|PED0E3833|Tap a page's name%sTap outside to go back
Launcher and Settings|P7959B952|Up / Down or %s page%s%s back
Launcher and Settings|P7BEE8432|Up / Down or Tab page%sEsc back
Launcher and Settings|PCAA03A5E|Esc
Launcher and Settings|PD3A6F9E6|Tap a macro, then its letter%sTap outside to go back
Launcher and Settings|P10438485|Arrows a letter%s%s put it there%s%s not now
Launcher and Settings|P88796DD3|Up / Down choose%s%s %s%s%s next page%s%s back
Launcher and Settings|PA1F68901|do it
Launcher and Settings|P8B87FC5A|pick its letter
Launcher and Settings|PFB8358EC|Tab
Launcher and Settings|P6E246E79|Tap to choose and change%sTap outside to go back
Launcher and Settings|PB0E78CD9|Up / Down a set%sLeft / Right Load or Save%s%s do it%s%s back
Launcher and Settings|P42D3A3FB|Up / Down a template%sLeft / Right Load or Save%s%s do it%s%s back
Launcher and Settings|PCD64CDD8|Up / Down choose%sLeft / Right a page%s%s set it%s%s back
Launcher and Settings|P5CE74C82|Left / Right a letter%s%s copy it there%s%s cancel
Launcher and Settings|P1C162EAC|Up / Down move the turn%s%s put it down
Launcher and Settings|P7394C0F3|Left / Right change%s%s list all%s%s next page%s%s back
Launcher and Settings|P97C5F357|Left / Right change%s%s list all%s%s macro%s%s back
Launcher and Settings|PB29AE96E|Tap a boss to fight it%sTap the arrows to scroll%sTap outside to go back
Launcher and Settings|P025FA8C5|%s fight%sUp / Down choose%s%s next page%s%s back
Launcher and Settings|P0EF55F5A|Enter fight%sUp / Down choose%sLeft / Right page%sTab next page%sEsc back
Launcher and Settings|P596924B7|Tap a song to play or stop it%sTap outside to go back
Launcher and Settings|P97EC9673|%s play / stop%s%s launcher song%sUp / Down choose%s%s back
Launcher and Settings|P8F65EA8C|Left / Right what plays the songs%sDown the songs%sEsc back
Launcher and Settings|PBC1D2D05|Enter play / stop%sL launcher song%sUp / Down choose%sTab what plays it%sEsc back
Launcher and Settings|P077029F5|Tap a mod to switch it%sTap outside to go back
Launcher and Settings|PA76F4689|%s on / off%s%s delete%s%s section%s%s back
Launcher and Settings|PD2D93C37|Enter on / off%sDel delete%sLeft / Right section%sEsc back
Launcher and Settings|PCCB49430|Tap one%sTap outside to go back
Launcher and Settings|P9413AA79|%s open%sUp / Down choose%s%s back
Launcher and Settings|P0E61FA66|Enter open%sUp / Down choose%sEsc back
Launcher and Settings|P85694DBA|Tap to choose%sTap outside to go back
Launcher and Settings|PD8694CB7|%s choose a run%sUp / Down%s%s next page%s%s back
Launcher and Settings|P5D64684A|Arrows move%s%s pick or drop%s%s back
Launcher and Settings|PABE0E28D|Left / Right choose%s%s do it%s%s back
Launcher and Settings|P2A5E96CA|more saves
Launcher and Settings|PE9F6E49F|Tap a save to play on from it%sTap outside to go back
Launcher and Settings|P905B9BCE|%s load%s%s%s%s%s back
Launcher and Settings|P677EE369|Left / Right 
Launcher and Settings|P4B5819FF|Enter load%s%s%s%sEsc back
Launcher and Settings|P49879D4B|%s%sTap outside to go back
Launcher and Settings|P08BB3853|Tap a setting to change it
Launcher and Settings|P098E2F54|Tap to choose
Launcher and Settings|P0059324B|Up / Down page%sRight open%s%s back
Launcher and Settings|P61AADCCB|Left / Right change%s%s page%s%s back
Launcher and Settings|P5BA57B19|%s choose%s%s back
Launcher and Settings|PC186F1C4|Up / Down page%sRight open%sEsc back
Launcher and Settings|PA91301F7|Left / Right change%sTab page%sEsc back
Launcher and Settings|PC7C77BE6|Enter choose%sEsc back
Launcher and Settings|PFDDA4CF7|Preview
Launcher and Settings|P1AC58893|No preview for this one.
Launcher and Settings|P38A3D0FE|Previews aren't made on phones yet.
Launcher and Settings|PB39416FA|The previews couldn't be made (psiv.log says why).
Launcher and Settings|PF442A923|Made from your ROM once it's installed.
Launcher and Settings|P558E1128|Making the previews from your ROM: %d of %d
Launcher and Settings|P9F565860|Off in the Boss Arena: every fight is fought fair.
Launcher and Settings|PB3E29F1A|South
Launcher and Settings|P6733095C|East
Launcher and Settings|P6B1595CE|West
Launcher and Settings|P675E4FA4|North
Launcher and Settings|P66E248CB|LB
Launcher and Settings|P7F0500D5|RB
Launcher and Settings|P353E0D45|Options
Launcher and Settings|P990DE47D|Create
Launcher and Settings|P4F856DD8|Share
Launcher and Settings|P5E4BAA18|View
Launcher and Settings|P3E892B4D|Select
Launcher and Settings|P9F8D355A|D-pad, left stick
Launcher and Settings|P2DC66DD6|On-screen pad
Launcher and Settings|P745FA12D|Arrow keys, WASD
Launcher and Settings|P3683F91E|Arrow keys
Launcher and Settings|P8CF00FA3|Two-finger tap (hold: menu)
Launcher and Settings|PE40AAFA0|Settings, Cheats
Launcher and Settings|P5B1D1C5C|Tap the small map
Launcher and Settings|PB8486BB1|Top-left button, Back
Launcher and Settings|PA8669D6C|Pause, fullscreen, screenshot
Launcher and Settings|P4AC0E87D|Reset to defaults
Launcher and Settings|P9A8B3048|Gamepad
Launcher and Settings|P0F44FB78|Touch
Launcher and Settings|P27D1A714|Keyboard
Launcher and Settings|P13C50D61|Press up
Launcher and Settings|P219B38C8|Press down
Launcher and Settings|P1144480D|Press left
Launcher and Settings|PCED074C6|Press right
Launcher and Settings|P3B483C4C|Press a key
Launcher and Settings|P85960BD1|Press a button
Launcher and Settings|P56A2C4C8|Pick a gamepad button and press the new one; one already doing something else swaps with it. Tap the field to walk there; touch the screen to bring the on-screen pad back.
Launcher and Settings|P7B96B3DF|Pick a key or button (or click it), then press the new one; one already doing something else swaps with it. Mouse: click the field to walk there, or a person to talk; a right click is Cancel.
Launcher and Settings|P8B3DC597|Now
Launcher and Settings|PE2688071|Story so far
Launcher and Settings|P189FB182|Hunters' Guild
Launcher and Settings|PA7490B3A|The journal fills in as the story goes on: start a new game, or continue one.
Launcher and Settings|P891A3EB8|HINT
Launcher and Settings|P19C40A00|Show a hint
Launcher and Settings|PD1D31328|Where to go and what to do, if you're stuck
Launcher and Settings|P24A573B5|Nothing yet: the story is just beginning.
Launcher and Settings|P2BD643C4|Offered
Launcher and Settings|PF9D8FCBE|Under way
Launcher and Settings|P53F82B3E|Report back
Launcher and Settings|P8DD31791|Done
Launcher and Settings|PC5CBC698|No jobs on the board yet. The Hunters' Guild in Aiedo posts new work as the story goes on.
Launcher and Settings|PBB66EC12|Hint: %s
Launcher and Settings|PC8580271|%s's %s, on in Mods: their whole game, with its own saves.
Launcher and Settings|P28AAA786|Its translators
Launcher and Settings|P02E22C5D|The menus in English. A translation of the game in another language is switched off.
Launcher and Settings|P0AE885D4|The menus only: no translation of the game in it is installed (Mods > Translations).
Launcher and Settings|PF52485DF|A draft: corrections welcome on Discord.
Launcher and Settings|P4545EBF7|Choose your language
Launcher and Settings|P130F9BA1|You can change it later: the flag at the top of the main menu.
Launcher and Settings|P8FAD2F27|Your copy of the game
Launcher and Settings|P61C17FA9|This port plays your own copy of Phantasy Star IV, the Mega Drive / Genesis cartridge (the USA one, or the Japanese original), and ships none of the game.
Launcher and Settings|P05EC4025|Choose your ROM file: a .bin, .md, .gen or .smd file, or the .zip or .7z it came in. It's checked, then kept with your saves in:
Launcher and Settings|P3BB5A2C9|Choose the ROM file
Launcher and Settings|PF7F62B49|Later
Launcher and Settings|P5EC8F1DA|A native port of Phantasy Star IV
Launcher and Settings|P966BD5C8|USA
Launcher and Settings|PA28F44FB|Japan
Launcher and Settings|P4A2CEC93|Choose which of your saves to play on.
Launcher and Settings|PB002A99B|Translations, sprites, music and voice packs: add them here, switch them on or off. Enhanced only.
Launcher and Settings|P79DB30D4|The Boss Arena and Wave Mode: the game's bosses again, or five battles in a row against the clock. Your saves are never touched.
Launcher and Settings|P142B2307|The Japanese original, Phantasy Star: Sennenki no Owari ni, with its own saves.
Launcher and Settings|P89600DD8|Your Phantasy Star IV (USA), checked and ready.
Launcher and Settings|P9D405F39|The ROM that's installed can't be used: Start game says why, then asks for another.
Launcher and Settings|P4F3DBCC7|Start game asks for your copy of Phantasy Star IV (USA, or the Japanese original): a .bin, .md, .gen or .smd file, or the .zip or .7z it came in.
Launcher and Settings|P36E8583B|The cartridge you play: Phantasy Star IV (USA), or the Japanese original, Phantasy Star: Sennenki no Owari ni. Each has its own saves.
Launcher and Settings|P1F26AFBF|The cartridge you play: Phantasy Star IV (USA), or the Japanese original, Phantasy Star: Sennenki no Owari ni. Japan asks for its ROM the first time.
Launcher and Settings|PEBCBC752|Classic: the original game, unchanged. Every addition is off.
Launcher and Settings|P21508EE1|Enhanced: modern text and battle menus, widescreen, battle depth and effects, and the port's other additions.
Launcher and Settings|PC9A041F2|The display, sound, battles and controls, and what each button does.
Launcher and Settings|P551224DF|Leave the game.
Launcher and Settings|PE78FDE99| -- Active music pack: %s
Launcher and Settings|P8C64CFBE| -- Custom music pack active
Launcher and Settings|P8989663B|The game saves here for you as you play: each time you come to a new place, and every few minutes on the way. It is one save, made over each time; your own saves are never touched. Settings > Game > Auto save turns it off.
Launcher and Settings|P126BEFB6|Auto
Launcher and Settings|PC26CA75A| meseta
Launcher and Settings|PFFB9C9E2|WAVE MODE   ·   %s
Launcher and Settings|P06D4B4AE|Run cleared
Launcher and Settings|PFCAA12A4|Run over
Launcher and Settings|P1367E77E|All %d battles won
Launcher and Settings|PF7B3F654|Defeated in battle %d, at %s
Launcher and Settings|P9704561E|Battle %d of %d
Launcher and Settings|P93A8938A|Time in battle so far  %s
Launcher and Settings|PDE869819|Press any button for Wave Mode
Launcher and Settings|PEAF27A69|BOSS ARENA   ·   %d of %d
Launcher and Settings|P51BA8399|Best %d:%02d
Launcher and Settings|PF3B7B573|Not beaten yet
Launcher and Settings|P8DCE1B30|Press any button for the Boss Arena
Launcher and Settings|P550DD0E4|BATTLE %d/%d  %s
Launcher and Settings|P0DD31C84|Install mod
Launcher and Settings|P6DED6199|No translations yet. Add one with the row below.
Launcher and Settings|PBF4C546E|No sprites yet. Add a mod the Sprite Workshop made with the row below.
Launcher and Settings|P89642FB4|Nothing else yet. A mod is also a folder you put in the mods folder, beside your saves:
Launcher and Settings|P066AD9CC|Add a translation
Launcher and Settings|P9D2A31A2|Add sprites
Launcher and Settings|P842B1650|Add a music or voice pack
Launcher and Settings|P842EFC23|Add a mod
Launcher and Settings|P415A8338|Pick the file you downloaded: a translation pack (.zip, .7z, .txt) or a fan translation's patch (.ips, .bps, or the .zip or .7z it came in). It goes in here, switched on.
Launcher and Settings|PEC423BF6|Pick a mod's .zip (or .7z), as the Sprite Workshop exports it. It goes in here, switched on.
Launcher and Settings|P47AD19F5|Pick the pack's .zip or .7z: a music pack goes in the music folder, the voice pack in voices. Switched on.
Launcher and Settings|PD7CF572D|Pick a mod's .zip or .7z. It goes in the mods folder, switched on, and shows in the sections it belongs to.
Launcher and Settings|PA5F5FD98|by %s
Launcher and Settings|P560794A9|%s%d sprite file%s
Launcher and Settings|P33F5844A|%s%d face%s for the game's letters%s
Launcher and Settings|PA59C233A|%sa translation: %d line%s%s
Launcher and Settings|P3A7122FA|%stheir whole game, with its own saves
Launcher and Settings|P4AD6974B|%s%d sound file%s
Launcher and Settings|P2A696A0F|nothing in it this version can use
Launcher and Settings|P78DD1956|Active: %s -- %d of the game's songs from the music folder
Launcher and Settings|P5233281C|%d of the game's songs from the music folder
Launcher and Settings|P3DCDCF50|None in the music folder: add a pack with the last row
Launcher and Settings|P45E42BFE|A music pack, or files of your own, playing in place of the game's songs.
Launcher and Settings|P139B37AE|%d takes: the party's shouts, grunts and breaths
Launcher and Settings|PEC6FA23D|None yet: add the voice pack with the last row
Launcher and Settings|P2D6B9727|The party shout as they attack, grunt when hit, draw breath as they cast.
Launcher and Settings|P0C506119|%d pages of the story voiced, %d of them in your own takes
Launcher and Settings|PA34F636B|%d pages of the story voiced
Launcher and Settings|PE3EE7DA6|The story's scenes spoken aloud. Off: they're read, as ever.
Launcher and Settings|P304FF7FB|None
Launcher and Settings|P42BE5FC8|Mods are off in Classic. Set Mode to Enhanced to use them.
Launcher and Settings|PAF128400|Original title
Launcher and Settings|P598B290E|Cinematic opening
Launcher and Settings|PDFC5F1C8|The game as it starts by itself: the title screen, its story and its own menu.
Launcher and Settings|P5E2E73DD|The story told as a film. A new game begins as it ends.
Launcher and Settings|PDF450AD5|Playing
Launcher and Settings|PDF9244B1|Launcher
Launcher and Settings|PB524972B|Playing: %s, %s
Launcher and Settings|P53CECF6D|on Algol
Launcher and Settings|PDCDAF41B|on Proto Algol
Launcher and Settings|P35AD7AA8|from your music pack
Launcher and Settings|PD6C70974|on the chip (no file for it in your pack)
Launcher and Settings|P3036F4FB|on the chip
Launcher and Settings|P412B4294|Playing the launcher's own song: choose one to hear it instead
Launcher and Settings|PAA8E0E70|Choose a song to hear it
Launcher and Settings|PBFCB0083|The launcher's song
Launcher and Settings|PF5924348|Set as launcher song
Launcher and Settings|P38D91C42|Won: %s in %d:%02d
Launcher and Settings|P9E6BAF40|Defeated by %s
Launcher and Settings|P786B0BE7|Boss %d of %d%s%s
Launcher and Settings|P90769D5A|Its picture is gathered from your ROM when you start your first fight here.
Launcher and Settings|P4E30EAC0|No picture yet.
Launcher and Settings|PF383876C|LV %d
Launcher and Settings|P027C0CB3|Tech: %s
Launcher and Settings|PB979AB8C|%c-Macro%s
Launcher and Settings|P873CD644|: empty
Launcher and Settings|PCD184169|Fight
Launcher and Settings|PD4A593D5|Saved sets
Launcher and Settings|P658F3664|Copy
Launcher and Settings|P618DBFAA|Clear macro
Launcher and Settings|PD337B9D7|Copy: choose the letter to copy to
Launcher and Settings|PB42B1B5E|What you change here is changed in the game right away.
Launcher and Settings|P427E4D26|These macros are locked for the whole run once it starts.
Launcher and Settings|P4D18EB0F|Kept for a rematch when you fight; macros set in battle are kept too.
Launcher and Settings|P5D6EC43B|%s's turn %d
Launcher and Settings|P5D8E2DCE|%d of %d
Launcher and Settings|P60FBF133|Move this turn up or down
Launcher and Settings|P9EC1411F|Then Up / Down moves it through the order
Launcher and Settings|PD8AC8794|Macro templates
Launcher and Settings|P68AFA209|Load
Launcher and Settings|P1EADF9E3|The Boss Arena and Wave Mode have these too. What someone can't do now becomes an Attack.
Launcher and Settings|PA18717A4|A template fits any fight: each turn is matched by character, and what one can't do there becomes an attack.
Launcher and Settings|PA381C060|Combinations are listed here once they have come off in a battle.
Launcher and Settings|P3439559C|Combinations found: %d of 14
Launcher and Settings|PBC270632|Combinations found: %d of 14, %d for this party
Launcher and Settings|PD22D2162|A set for whoever is in the party now, all at once.
Launcher and Settings|PD3EA5D32|The macros as they were before you changed them here.
Launcher and Settings|PF98713E8|A combination: it comes off when no enemy acts between them. Whoever goes first guards, so an enemy is left for it.
Launcher and Settings|P911B7586|What it holds now
Launcher and Settings|P974C90C8|Stays as it is
Launcher and Settings|PBA8148C6|in already
Launcher and Settings|PC6C0558C|Costs nothing: as often as you like
Launcher and Settings|PE6980DFF|Not enough left for it now. Rested: %d round%s
Launcher and Settings|PE3DC5737|Enough for %d round%s
Launcher and Settings|P0E5AA5A1|Enough for %d round%s now, %d when rested
Launcher and Settings|P1FCAB058|Their turns line up about %d times in 100
Launcher and Settings|PDE5F9FE7|Which letter? %c now: %s
Launcher and Settings|P9B85A98F|%c now: %s
Launcher and Settings|P2349AA29|Five battles in a row. The party and its macros stay the same for all five; after each win the party gets some HP and TP back, and anyone who fell gets up. The clock runs only in battle.
Launcher and Settings|P5999DE19|Level %d%s%d battles%s%d to pick from
Launcher and Settings|P407E51A1|Items: %s
Launcher and Settings|P25CA8BB5|Best %s%s
Launcher and Settings|P72D8FA90|Not cleared yet
Launcher and Settings|PE84AC5F5|Party: 
Launcher and Settings|P019A03AA|none yet (up to five)
Launcher and Settings|P61F3FD52|Start run
Launcher and Settings|PB39FC760|Macros 
Launcher and Settings|P7B78D5D6|No macros: A will be everyone attacking
Launcher and Settings|PB0867A25| set
Launcher and Settings|P69EB06D6|Once the run starts, the party and its macros can't be changed.
Launcher and Settings|P5D0D05DA|Time in battle%sa new best
Launcher and Settings|PC558A66F|Time in battle%sbest %s
Launcher and Settings|P15704176|Defeated in battle %d of %d, at %s
Launcher and Settings|P2D72FE8C|Fell
Launcher and Settings|P77F588CA|Flawless
Launcher and Settings|P5A062A15|Standing
Launcher and Settings|PE4927D4E|Nobody fell: a flawless run
Launcher and Settings|PB25011DD|Flawless: those who never fell in the run
Launcher and Settings|P2F16C474|Everyone fell at least once
Launcher and Settings|P7E879B86|Run again
Launcher and Settings|P24C3BF7F|Wave Mode
Launcher and Settings|P4D03C72C|%d seconds ago
Launcher and Settings|PC2270E4C|%d:%02d ago
Launcher and Settings|P628E5A9E|Go back
Launcher and Settings|PF155A7D0|How far? The game waits.
Launcher and Settings|P5EFAFA70|Originally directed by
Launcher and Settings|P81593004|Rieko Kodama
Launcher and Settings|PE07EB3A0|Toru Yoshida
Launcher and Settings|PDA5F8FED|Written by
Launcher and Settings|P26390F7F|Akinori Nishiyama
Launcher and Settings|PC7F5ED40|English translation
Launcher and Settings|PB63A8126|Sega of America
Launcher and Settings|P3C29CCCD|a fan project by
Launcher and Settings|PA6EE05D0|MotaviaWorks
Launcher and Settings|P9CA46448|and fans
Launcher and Settings|PC535D401|Not affiliated with or endorsed by SEGA.
Launcher and Settings|PAD1593AA|Tap again to skip
Launcher and Settings|PF3D52400|Press again to skip
Launcher and Settings|PE943DE2B|Boss Arena
Launcher and Settings|P0817A44D|Jukebox
Launcher and Settings|PCC2BA7A6|Ready-made
Launcher and Settings|P13EF3B14|Saves %d-%d
Launcher and Settings|PDE281FEB|Paused
Launcher and Settings|P6C4432EB|Yes, quit
Launcher and Settings|P88B03DA1|No, keep playing
Launcher and Settings|P03E57931|Yes, to the menu
Launcher and Settings|PF84E149F|Return to the menu?
Launcher and Settings|PF165E3FA|Quit the game?
Launcher and Settings|PEF6D0D25|Anything since you last saved in the game is lost.
Launcher and Settings|PB50E71FB|ran dry
Launcher and Settings|PD1D5960A|World map: off (Settings, Game)
Launcher and Settings|P05949F06|No map here
Launcher and Settings|PA5C57024|The party can't walk from here now
Launcher and Settings|P565A1968|No way there by %s
Launcher and Settings|P55293D84|No way there on foot
Launcher and Settings|PD0EF9EAA|Driving there
Launcher and Settings|PDFCE55F2|Walking there
Launcher and Settings|P6DF33602|D-pad or stick: move      LB / RB: zoom      %s: walk there      %s: close
Launcher and Settings|PB2F92987|Drag: move      Pinch: zoom      Tap a place: walk there
Launcher and Settings|P40E56B02|Drag or arrows: move      Wheel or + / -: zoom      Click or Enter: walk there      M or Esc: close
Launcher and Settings|P088145B7|Journal updated
Launcher and Settings|P6EDD9FB2|Macros follow the party
Launcher and Settings|P6F745EFA|%s is in the macro templates now
Launcher and Settings|PD9568DC9|%d combinations are in the macro templates now
Launcher and Settings|PAE5B36DB| (no voice)
Launcher and Settings|P4D47F0F4|PSIV test pad
"""

COLUMNS = ['id', 'where', 'speaker', 'english', 'translation']
PAGE = '{page}'
CUT = '{cut}'                      # $F7: the box closes or the scene does something, then the line goes on
BREAK = re.compile(r'\{page\}|\{cut\}')
LINE_UNITS = 32                    # the box's line: 32 letters; a full-width character counts as two
PAGE_LINES = 2


class Problem(Exception):
    pass


# ---------------------------------------------------------------------------- the ROM
def read_rom(path):
    data = open(path, 'rb').read()
    if path.lower().endswith('.zip') or data[:2] == b'PK':
        import zipfile
        with zipfile.ZipFile(io.BytesIO(data)) as z:
            names = [n for n in z.namelist() if n.lower().endswith(('.bin', '.md', '.gen', '.smd'))]
            if not names:
                raise Problem('no ROM inside %s' % path)
            data = z.read(names[0])
    if len(data) % 16384 == 512:                           # a .smd: a header, then blocks with the
        body, out = data[512:], bytearray(len(data) - 512)  # odd bytes first, the even ones after
        for b in range(0, len(body), 16384):
            blk = body[b:b + 16384]
            out[b + 1:b + 16384:2] = blk[:8192]
            out[b:b + 16384:2] = blk[8192:]
        data = bytes(out)
    if hashlib.sha1(data).hexdigest() != ROM_SHA1:
        raise Problem('%s is not the Phantasy Star IV (USA) ROM this tool reads (as PSIV Recomp does).' % path)
    return data


def kosinski(data, at):
    """the bytes a Kosinski stream unpacks to"""
    out = bytearray()
    pos = at + 2
    desc, bits = data[at] | data[at + 1] << 8, 16

    def bit():
        nonlocal desc, bits, pos
        b = desc & 1
        desc >>= 1
        bits -= 1
        if not bits:
            desc, bits = data[pos] | data[pos + 1] << 8, 16
            pos += 2
        return b

    while True:
        if bit():
            out.append(data[pos])
            pos += 1
            continue
        if bit():
            lo, hi = data[pos], data[pos + 1]
            pos += 2
            offset = (hi & 0xF8) << 5 | lo
            offset -= 0x2000
            count = hi & 7
            if count:
                count += 2
            else:
                count = data[pos]
                pos += 1
                if count == 0:
                    break
                if count == 1:
                    continue
                count += 1
        else:
            count = (bit() << 1 | bit()) + 2
            offset = data[pos] - 0x100
            pos += 1
        for _ in range(count):
            out.append(out[offset])                        # (offset is negative: from the end)
    return bytes(out)


# ---------------------------------------------------------------------------- a line, as text
def tag(code, args=()):
    return '{%02X%s}' % (code, ':' + ','.join('%02X' % a for a in args) if args else '')


def split_lines(bank_no, raw):
    """a bank's bytes -> its lines, each a list of tokens: ('t', text) or ('c', code, args)"""
    lines, cur, text, i = [], [], [], 0

    def flush():
        if text:
            cur.append(('t', ''.join(text)))
            text.clear()

    while i < len(raw):
        b = raw[i]
        i += 1
        if b < 0xF0:
            text.append(CHARS.get(b) or '{%02X}' % b)
            continue
        flush()
        if b == 0xFF:
            lines.append(cur)
            cur = []
            continue
        n = 0
        if b == 0xF2:
            n = 1 + ACTION_BYTES.get(raw[i] if i < len(raw) else 0, 0)
        elif b == 0xF4:
            n = 2 if bank_no in TWO_BYTE_PORTRAIT else 1
        elif b in (0xF5, 0xF6, 0xFA):                      # (the event's number is a word)
            n = 2
        elif b == 0xF9:
            n = 1
        cur.append(('c', b, tuple(raw[i:i + n])))
        i += n
    flush()
    if cur:                                                # (the padding after the last line)
        if any(t[0] == 't' and t[1].strip() for t in cur):
            lines.append(cur)
    return lines


def line_text(tokens):
    """the workbook's cell: letters, a new line for $FC, {page} ($FD) and {cut} ($F7) each on a line of
    its own, and a {tag} for every other code"""
    out = []
    for t in tokens:
        if t[0] == 't':
            out.append(t[1])
        elif t[1] == 0xFC:
            out.append('\n')
        elif t[1] == 0xFD:
            out.append('\n' + PAGE + '\n')
        elif t[1] == 0xF7:
            out.append('\n' + CUT + '\n')
        else:
            out.append(tag(t[1], t[2]))
    return re.sub(r'\n*(\{page\}|\{cut\})\n*', r'\n\1\n', ''.join(out)).strip('\n')


def speakers(tokens):
    seen = []
    for t in tokens:
        if t[0] == 'c' and t[1] == 0xF4 and t[2] and t[2][0]:
            name = PORTRAITS.get(t[2][0], 'portrait %02X' % t[2][0])
            if name not in seen:
                seen.append(name)
    return ', '.join(seen)


def has_words(tokens):
    return any(t[0] == 't' and re.search(r'[A-Za-z0-9]', re.sub(r'\{..\}', '', t[1])) for t in tokens)


def short_lines(rom):
    """the names and messages: {id: (heading, '', text)}, id = T and the entry's address"""
    out = {}
    for row in SHORT_TABLES.strip().split('\n'):
        name, cs, entries = row.split('|')
        chars = CHARS if cs == '1' else WIN_CHARS
        for e in entries.split(';'):
            at, lens = e.split('.')
            pos, parts = int(at, 16), []
            for n in lens.split('+'):
                n = int(n, 16)
                parts.append(''.join(chars.get(b, '?') for b in rom[pos:pos + n]))
                pos += n + 1
            if re.search(r'[A-Za-z0-9]', ''.join(parts)):  # (not the windows' bare colons and rules)
                out['T%06X' % int(at, 16)] = (name, '', '\n'.join(parts))
    return out


def game_lines(rom):
    """every line of dialogue with words in it: {id: (where, speaker, text)}; and how many there are"""
    out, total = {}, 0
    for n, at in enumerate(BANKS, 1):
        for k, tokens in enumerate(split_lines(n, kosinski(rom, at))):
            total += 1
            if has_words(tokens):
                out['D%02d.%03X' % (n, k)] = (WHERE[n - 1], speakers(tokens), line_text(tokens))
    out.update(short_lines(rom))
    for row in PORT_WORDS.strip().split('\n'):
        heading, i, text = row.split('|', 2)
        out[i] = (heading, '', text.replace('\\n', '\n'))
    return out, total


# ---------------------------------------------------------------------------- the workbook
def read_workbook(path):
    with open(path, encoding='utf-8-sig', newline='') as f:
        rows = list(csv.DictReader(f))
    if not rows or any(c not in rows[0] for c in ('id', 'translation')):
        raise Problem('%s is not a workbook of this tool (no id / translation columns).' % path)
    for r in rows:
        for c in COLUMNS:
            r[c] = (r.get(c) or '').replace('\r\n', '\n').replace('\r', '\n')
    return rows


TAG = re.compile(r'\{[^{}]*\}')
FILLS = re.compile(r'%[-+ 0#]*[0-9.]*[lhz]*[a-zA-Z]')    # what a line of the port's puts a name or a number in place of


def tags_of(text):
    """the codes a text carries, in order, without the page ends (those are counted apart)"""
    return [t for t in TAG.findall(text) if t != PAGE]


def width(s):
    return sum(2 if unicodedata.east_asian_width(c) in 'WF' else 1 for c in TAG.sub('', s))


def check_rows(rows, originals):
    """-> (problems, warnings, translated): each a list of (id, words)"""
    problems, warnings, done, seen = [], [], 0, set()
    for r in rows:
        i, tr = r['id'].strip(), r['translation']
        if not i:
            continue
        if i in seen:
            problems.append((i, 'this line is in the workbook twice'))
        seen.add(i)
        en = originals[i][2] if originals and i in originals else r['english']
        if originals is not None and i not in originals:
            problems.append((i, 'there is no such line in the game'))
            continue
        if not tr.strip():
            continue
        done += 1
        stray = TAG.sub('', tr)
        if '{' in stray or '}' in stray:
            problems.append((i, 'a { or } that is not part of a code'))
        if i.startswith('P') and FILLS.findall(tr.replace('%%', '')) != FILLS.findall(en.replace('%%', '')):
            problems.append((i, 'it has to keep %s, in that order' % (' '.join(FILLS.findall(en)) or 'no % at all')))
        if i[0] in 'TP':                                   # a name or a message: no codes, no boxes
            if TAG.search(tr):
                problems.append((i, 'a name or a message takes no codes'))
            a, b = len(en.split('\n')), len(tr.strip('\n').split('\n'))
            if a != b:
                warnings.append((i, '%d lines where the game\'s has %d' % (b, a)))
            continue
        if tags_of(tr) != tags_of(en):                     # (the game follows its own codes: only one it has not is wrong)
            (problems if set(tags_of(tr)) - set(tags_of(en)) else warnings).append(
                (i, 'the codes differ from the original: it has %s, the translation %s'
                 % (' '.join(tags_of(en)) or 'none', ' '.join(tags_of(tr)) or 'none')))
        if tr.count(PAGE) != en.count(PAGE):
            warnings.append((i, '%d pages where the original has %d' % (tr.count(PAGE) + 1, en.count(PAGE) + 1)))
        for page in BREAK.split(tr):
            lines = [x for x in page.strip('\n').split('\n')]
            if len(lines) > PAGE_LINES:
                warnings.append((i, 'a page of %d lines (the box shows %d)' % (len(lines), PAGE_LINES)))
            for x in lines:
                if width(x) > LINE_UNITS:
                    warnings.append((i, 'a line %d wide (the box is %d: a full-width character counts as two): %s'
                                     % (width(x), LINE_UNITS, x.strip()[:40])))
    return problems, warnings, done


# ---------------------------------------------------------------------------- the commands
def cmd_extract(a):
    lines, total = game_lines(read_rom(a.rom))
    kept = {}
    try:                                                   # a workbook already there: its work is kept
        for r in read_workbook(a.output):
            if r['translation'].strip():
                kept[r['id'].strip()] = r['translation']
    except (OSError, Problem):
        pass
    with open(a.output, 'w', encoding='utf-8-sig', newline='') as f:
        w = csv.writer(f, lineterminator='\r\n')
        w.writerow(COLUMNS)
        for i, (where, who, text) in lines.items():
            w.writerow([i, where, who, text, kept.get(i, '')])
    short = sum(1 for i in lines if i.startswith('T'))
    print('%s: %d lines of dialogue (of the game\'s %d; the rest are codes alone) and %d names and messages%s'
          % (a.output, len(lines) - short, total, short, '; %d translations kept' % len(kept) if kept else ''))
    print('It holds the game\'s own words: keep it to yourself. "pack" writes the file to share.')


def report(rows, originals):
    problems, warnings, done = check_rows(rows, originals)
    total = len(originals) if originals else len([r for r in rows if r['id'].strip()])
    for i, words in problems:
        print('PROBLEM  %s: %s' % (i, words))
    for i, words in warnings:
        print('warning  %s: %s' % (i, words))
    print('%d of %d lines translated (%.1f%%); %d problems, %d warnings'
          % (done, total, 100.0 * done / total if total else 0, len(problems), len(warnings)))
    return problems


def cmd_check(a):
    rows = read_workbook(a.workbook)
    originals = game_lines(read_rom(a.rom))[0] if a.rom else None
    if originals is None:
        print('(no --rom: checked against the workbook\'s own english column)')
    return 1 if report(rows, originals) else 0


def cmd_pack(a):
    rows = read_workbook(a.workbook)
    originals = game_lines(read_rom(a.rom))[0] if a.rom else None
    if report(rows, originals):
        raise Problem('not packed: the problems above come first.')
    out = a.output or 'psiv-%s.txt' % re.sub(r'[^A-Za-z0-9_-]+', '-', a.language).strip('-').lower()
    n = 0
    with open(out, 'w', encoding='utf-8', newline='\n') as f:
        f.write('# PSIV Recomp translation pack\nformat = 1\nlanguage = %s\n' % a.language)
        for r in rows:
            if r['id'].strip() and r['translation'].strip():
                f.write('\n[%s]\n%s\n' % (r['id'].strip(), r['translation'].strip('\n')))
                n += 1
    print('%s: %d lines, your translation alone' % (out, n))


def main():
    p = argparse.ArgumentParser(description='PSIV Recomp: the translators\' tool')
    sub = p.add_subparsers(dest='cmd', required=True)
    e = sub.add_parser('extract', help='your ROM\'s dialogue into a workbook')
    e.add_argument('rom')
    e.add_argument('-o', '--output', default='psiv-dialogue.csv')
    c = sub.add_parser('check', help='look a workbook\'s translation over')
    c.add_argument('workbook')
    c.add_argument('--rom', help='check against the game itself, not the english column')
    k = sub.add_parser('pack', help='the file to share: your translation alone')
    k.add_argument('workbook')
    k.add_argument('--language', required=True, help='its name as players will see it')
    k.add_argument('-o', '--output')
    k.add_argument('--rom')
    a = p.parse_args()
    for stream in (sys.stdout, sys.stderr):                # a console that lacks a character shows "?"
        if hasattr(stream, 'reconfigure'):
            stream.reconfigure(errors='replace')
    try:
        return {'extract': cmd_extract, 'check': cmd_check, 'pack': cmd_pack}[a.cmd](a) or 0
    except Problem as ex:
        print(ex, file=sys.stderr)
        return 1
    except OSError as ex:
        print('%s: %s' % (ex.filename, ex.strerror), file=sys.stderr)
        return 1


if __name__ == '__main__':
    sys.exit(main())
