"""The levels' own copies of shared animation sets they draw only a few animations of (tools/pack_level_subsets.py
packs them; game.c reads a level's copy in place of the set): {set: {level: the animations it draws, lowercase}}.

A shared set's animations are spread over all its sheets, so a level drawing a few of them loaded most of the set
(the Turtle Tenderizer's 2.4 MB in every level for its wheel; the explosions' 2-6 MB for one to six of them). A copy
puts those animations' pieces on its first sheets; it still holds every animation (the others after them, loaded
only if they're ever drawn).

The lists: every animation the level's preload asks for, for each of the 11 characters (a sweep of every stage,
each character), with every animation the stages' recorded runs play (scene_test, all of extracted/scene) and the
set's first animation (an animator's start); a set is listed for a level only when no one there preloads all of it
and the copy saves a quarter of a MB or more. Prop copies (anim/<set>__Stage_NN.anm, tools/prop_subsets.py) are
packed the same way, by their own path.
"""

LEVEL_ANIMS = {
    'anim/BG/Level04/Level04.anm': {
        'Stage_04': ['bggiraffe1', 'bggiraffe2', 'bghippo1', 'bghippo2', 'crashedtt4x4smoke', 'puddle01', 'puddle02', 'puddle03', 'puddle04', 'puddle05', 'puddle06', 'puddle07', 'puddle08', 'puddle09', 'puddle10', 'watertanks01', 'watertanks02'],
    },
    'anim/Bosses/Metalhead/Cutscene/Cutscene.anm': {
        'Stage_10': ['capsuleintact', 'capsulespark', 'capsulesparkcutout'],
    },
    'anim/Bosses/TurtleTenderizer/TurtleTenderizer.anm': {
        'Stage_01': ['tt4x4movingforward', 'tt4x4wheel'],
        'Stage_02': ['tt4x4movingforward', 'tt4x4wheel'],
        'Stage_04': ['tt4x4movingforward', 'tt4x4wheel'],
        'Stage_05': ['tt4x4movingforward', 'tt4x4wheel'],
        'Stage_06': ['tt4x4movingforward', 'tt4x4wheel'],
        'Stage_07': ['tt4x4movingforward', 'tt4x4wheel'],
        'Stage_08': ['tt4x4movingforward', 'tt4x4wheel'],
        'Stage_09': ['tt4x4movingforward', 'tt4x4wheel'],
        'Stage_10': ['tt4x4movingforward', 'tt4x4wheel'],
        'Stage_11': ['tt4x4movingforward', 'tt4x4wheel'],
        'Stage_12': ['tt4x4movingforward', 'tt4x4wheel'],
        'Stage_13': ['tt4x4movingforward', 'tt4x4wheel'],
        'Stage_14': ['tt4x4movingforward', 'tt4x4wheel'],
        'Stage_15': ['tt4x4movingforward', 'tt4x4wheel'],
        'Stage_16': ['tt4x4movingforward', 'tt4x4wheel'],
    },
    'anim/Cutscene/Bebop/Bebop.anm': {
        'Stage_04': ['fallin', 'looneyrun', 'ropedrop', 'suitleaning', 'surprised', 'suspended', 'walkingdazed'],
    },
    'anim/Cutscene/BossBanners/BossBanners.anm': {
        'Stage_03': ['greensplash', 'speedlines', 'turtletenderizerbanner'],
        'Stage_04': ['dirtbagandgroundchuckbanner', 'greensplash', 'speedlines'],
        'Stage_06': ['greensplash', 'speedlines', 'tempestrabanner'],
        'Stage_07': ['beboprocksteadybanner', 'greensplash', 'speedlines'],
        'Stage_08': ['greensplash', 'speedlines', 'wingnutbanner'],
        'Stage_09': ['greensplash', 'leatherheadbanner', 'speedlines'],
        'Stage_11': ['greensplash', 'speedlines', 'zoraxbanner'],
        'Stage_13': ['chromedomebanner', 'greensplash', 'speedlines', 'traagbanner'],
        'Stage_14': ['greensplash', 'slashbanner', 'speedlines'],
        'Stage_15': ['greensplash', 'kraangbanner', 'shredderbanner', 'speedlines'],
        'Stage_16': ['greensplash', 'speedlines', 'statuebanner', 'suppershredderbanner'],
    },
    'anim/Cutscene/ZooChasm/ZooChasm.anm': {
        'Stage_04': ['zoocrack', 'zoopedestal'],
    },
    'anim/FX/Explosions/Explosions.anm': {
        'Stage_02': ['32x32', 'grenadeexplosion'],
        'Stage_03': ['32x32', 'explosionroundsmall', 'smallerexplosion'],
        'Stage_06': ['32x32', 'explosionclustershorter'],
        'Stage_07': ['32x32', 'grenadeexplosion'],
        'Stage_08': ['32x32', 'smallerexplosion'],
        'Stage_10': ['32x32', 'explosioncluster', 'smallerexplosion'],
        'Stage_11': ['32x32', 'smallerexplosion'],
        'Stage_12': ['32x32', 'smallerexplosion'],
        'Stage_13': ['32x32', 'grenadeexplosion', 'smallerexplosion'],
        'Stage_14': ['32x32', 'grenadeexplosion'],
        'Stage_15': ['32x32', 'explosioncluster', 'explosionclustershorter', 'grenadeexplosion', 'smallerexplosion'],
        'Stage_16': ['32x32', 'explosioncluster', 'explosiongreenclusterend', 'explosiongreenclusterloop', 'explosiongreenclusterstart', 'smallerexplosion'],
    },
}
