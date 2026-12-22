ogles2-texfirst
===============

What the first draw with a new texture costs: BC1, BC3 and RGBA8 textures of
128 to 1024 texels a side with their whole mip chains, all loaded, then drawn
once each, and once more. Three ways: "plain"; "sub" (level 0's first texels
given again after the load, which makes the GPU copy then); "frag" (plain,
with the system's free memory in many small pieces). Nothing to see. The
times are microseconds a texture; about half a minute.

    CD <where you copied it>/ogles2-texfirst
    Execute Run-TexFirst

The results are in results/texfirst.txt. An ogles3.library installed in LIBS:
is the one that runs.
