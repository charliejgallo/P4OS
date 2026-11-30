/*
 * CAUCE - the levels (see cc_levels.h).
 *
 * Made by tools/cc_harness.c gen: a random way from the entry to the exit,
 * the other cells filled, the hole walked about to scramble it, and kept
 * when the breadth-first search's least was the one wanted. "verify" checks
 * every map, every least and every solution.
 *
 *   1-4    4x4, wood only, least 2 to 5
 *   5-8    a stone (5, 8) and a metal piece (7), least 6 to 9
 *   9-16   crossings (9, 11, 13, 15), least 10 to 20
 *   17-32  5x5, least 12 to 28 (1-24 come from the round watch's game)
 *   33-48  6x6, least 15 to 27: under a million positions to search for
 *          most, up to 17 million for the hardest
 */
#include "cc_levels.h"

static const cc_level_t LEVELS[] = {
    { "F<##/|#F#/|#-s/L-J.",  2, "RD" },
    { "###v/#s||/#|#J/#L-.",  3, "DDR" },
    { "####/e-7#/LF-J/.<-F",  4, "DLLL" },
    { ".7-#/v#7#/JFL7/Le-J",  5, "LUURU" },
    { "##7s/7-.|/-#F|/@^LJ",  6, "DRUULD" },
    { "#v##/##|#/#J|#/.n##",  7, "DLLDRUL" },
    { "e--3/#F<./#-J|/L###",  8, "URRURDLU" },
    { ".@F7/-F|^/n|7|/#LJL",  9, "ULLURDLUL" },
    { "-L7./F7-^/e-+-/-#J|", 10, "RURDRULULU" },
    { "L-7|/F|wJ/v#JF/Lh.@", 11, "DLDDRRRULDR" },
    { ".v7J/J|+F/L|Ls/#F#J", 12, "ULURDLUULDDD" },
    { "LvJ|/|1JF/L@F7/e.-J", 14, "LDDLDRULUURDDL" },
    { "7LF</+L|3/Fw.J/|L7#", 15, "DRRUULLDDRDRUUU" },
    { "F.@s/7|L|/JF|J/^@-|", 16, "UULDRRULDRDLUULU" },
    { ">F.F/@77J/LJ|i/+FJn", 18, "LURDRUULDRURULLDDD" },
    { "vJL-/L.J7/F|i|/e-7|", 20, "URDLLLUURRDDLLUURRDD" },
    { ".<-7-/FL-7@/7F-JL/s#-J#/L|-|7", 12, "ULLUULURDRUL" },
    { "F-7.#/isJJ|/|#L--/LF-77/|L<#L", 14, "UUURRRULDRDLUR" },
    { "##F|-/-#L77/F+@|n/.#F+L/#+^J7", 16, "DDLLDLUUULURDDDR" },
    { "JF--7/@|@7^/-Lh#7/##F|J/.n#7L", 18, "DLLULLDDRURULLDRDD" },
    { "F7F-w/|Lx-|/|@-##/L-7^./L|J#F", 20, "DRRURRULLDRULLLDDRRU" },
    { "F<@-+/LF-#7/7|-#-/sJ@7|/.L7J-", 22, "LDDDLLULDRRULUULDDDRUU" },
    { "|.|Lw/F7|JF/+@|-|/-|@-7/1||J^", 24, "LLULUURDRDDLUULDRUULDDRR" },
    { ".eJ73/|#F|^/|F@#L/7+-+|/L7@J7", 26, "UUUULDDRULDRDLUULLDDRDLURR" },
    { "+#F7J/F3|L7/|L#-J/^+#@#/#L|w.", 19, "DDDRDRULURRULURDDLD" },
    { "#-#-7/FLL##/-7L7^/7s-h7/@.L-J", 20, "LDDRDDLLULDRURDLURRR" },
    { "#@2-7/7-x-J/|L|||/||J@./>LF-w", 21, "DRRRRDLURULULDDRUULDD" },
    { "-##+#/F7L<#/@7LL7/e-xJ7/.#|L+", 21, "LDDDRDLLUULLDDRRURUUU" },
    { "vJ77+/F|hLF/||@J7/1J@eJ/.+#J-", 22, "LDDDRULUULLLDDRDDLUUUU" },
    { "J-|F7/FnFL7/L7-|L/7F27|/.@^LJ", 23, "DDDDLLUURRDDLLULLDRUULD" },
    { "F#+e7/J@#||/F7#F|/@||Li/JL<.4", 25, "DDRULDRRULDDDRRUULLDLUURD" },
    { "JFL7+/FF-|7/^@|FJ/FJF1./FLhw@", 28, "DDDRULDRRRRULDLUULDLDRURUURR" },
    { ".F7@##/^-FL7#/|##||#/##|||#/#|FJ#-/-L#--w", 15, "LULLLUURRUURDLD" },
    { "F--<##/FF.F-#/||JFJ-/JLF|F7/|eJ-J#/-##@-#", 15, "LURRRDDLLUURULL" },
    { "@.w###/|F--#7/#7LL7J/#|L#77/##-|-|/##-L^#", 16, "ULURDLULLLUURRDR" },
    { "+--JF|/v77--7/.@F-xJ/|L|J|#/#7n||-/#|L--J", 16, "ULUULLLLDRRDDDLD" },
    { "#|-e-7/##|-J|/|FL|F7/.|F@7J/##7#^#/|-|JF#", 18, "LLULULLDDDDRULURDR" },
    { "7-L-#./F|+7F</LL3+-L/7+|@J7/L|#w#L/#L-|F7", 18, "RUURDDRRURUULUULDR" },
    { "@##F#-/##F|#|/|+7Ls-/#-h7L+/vLFJJ|/.L-7|J", 19, "LDDDLLULLUURRDRRULD" },
    { "+-#-F-/|L--w7/F7+-J|/#2J7@7/LF<+-|/|.-##|", 19, "DRULLLDDDRRDDRUULDD" },
    { "-----J/FL@e7#/|J|FF-/##xF-|/@v#JJJ/.LL7||", 20, "LLDLDLLDRUUURRDLDLUL" },
    { ".w-7JJ/FL-F7J/F#L7|@/F#-77|/JFvL#J/LhJJ+F", 21, "ULLDLUUULULDRDRRRUURD" },
    { ".#e#-@/2#+|7|/-77L|#/|||L#@/||FJ##/^###JJ", 22, "LULLLDRURURRULLLURDDLU" },
    { "##-7F|/JF||#@/F|F+-w/-|L|@./^#-x7+/F#LJ#F", 23, "UURRRDDDDDRUULDRRUULDRD" },
    { "F|L77|/LF-|L7/+|J7-L/@1-@J^/.e7##|/7JJJ#L", 24, "ULLDDDLDLUUURRDDLDLULDRD" },
    { "|F--7-/|e#-|+/||L--#/.@|7#7/i#@v+J/1--J|+", 25, "DDDLLLUURDLLULUURDDRDLLUU" },
    { "7F@-F7/-F+J7|/J71Fni/#|#-7J/|<-LJ@/FL--J.", 26, "RDDRDDDLLURRDLURRRUURUULLD" },
    { ".|F7#J/@^|--7/-F1FJ7/-||hLJ/7J-7-@/J#LeJ#", 27, "LLLUULLDRUUURRDRDRUULLDRULU" },
};

int cc_level_count(void)
{
    return (int)(sizeof LEVELS / sizeof LEVELS[0]);
}

const cc_level_t *cc_level_get(int i)
{
    if (i < 0) i = 0;
    if (i >= cc_level_count()) i = cc_level_count() - 1;
    return &LEVELS[i];
}
