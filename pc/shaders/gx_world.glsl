// A battle's map and the sky behind it, as pc/gx_world.c sends them once a frame (PcBwFrame)
layout(set=3,binding=1) uniform World {
    vec4 skyColor;
    vec4 fogColor;
    vec4 fogRange;
    // A move's effect on the background: a colour, and how far the map goes toward it
    vec4 tintColor;
    // The battle sky's clouds: how far round they have gone, in heights of the scene, and how much of them shows
    vec4 clouds;
    // The rest of that sky: how far right of the scene's middle the sun or the moon stands, in heights of the scene;
    // the hour (0 morning to 4 the dead of night); how much of the far hills shows; and 1 where there is such a sky
    vec4 heavens;
    // How soft the shadows' edges are (0 to 1), how dark they are and how many there are
    vec4 shadowStyle;
    // The box outside which none of them falls: its middle, and how far it reaches from there
    vec4 shadowMiddle, shadowReach;
    // Where each Pokémon stands (x, the height of its ground, z) and its shadow's radius
    vec4 shadows[8];
};
