/* P4OS - ScummVM: the engines' detection linked into this module (base/plugins.cpp
 * includes this; the build defines SVM_MOD_<ENGINE> for each module, and
 * SVM_MOD_ALL in the simulator). */
#if defined(SVM_MOD_ALL) || defined(SVM_MOD_DETECT) || defined(SVM_MOD_SCUMM)
LINK_PLUGIN(SCUMM_DETECTION)
#endif
#if defined(SVM_MOD_ALL) || defined(SVM_MOD_DETECT) || defined(SVM_MOD_AGI)
LINK_PLUGIN(AGI_DETECTION)
#endif
#if defined(SVM_MOD_ALL) || defined(SVM_MOD_DETECT) || defined(SVM_MOD_SCI)
LINK_PLUGIN(SCI_DETECTION)
#endif
#if defined(SVM_MOD_ALL) || defined(SVM_MOD_DETECT) || defined(SVM_MOD_SKY)
LINK_PLUGIN(SKY_DETECTION)
#endif
#if defined(SVM_MOD_ALL) || defined(SVM_MOD_DETECT) || defined(SVM_MOD_QUEEN)
LINK_PLUGIN(QUEEN_DETECTION)
#endif
#if defined(SVM_MOD_ALL) || defined(SVM_MOD_DETECT) || defined(SVM_MOD_LURE)
LINK_PLUGIN(LURE_DETECTION)
#endif
#if defined(SVM_MOD_ALL) || defined(SVM_MOD_DETECT) || defined(SVM_MOD_DRASCULA)
LINK_PLUGIN(DRASCULA_DETECTION)
#endif
