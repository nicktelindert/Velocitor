### 2. Uitbreiding: AI-teksturen naar 256×256 per tegel (4×)
We have original textures from a dos game which are 64x64 and upscaled textures which are 256x256, the upscaled once are put in a large PNG texture atlas.

# Remove the single PNG atlasses
The is a bug in the PNG texture atlasses because every row with textures is repeated 16x... Of the 16 the first row is unique and the next 15 are copies... how did that happen?
We can remove these single PNG atlasses and create single textures and create the atlas like we do with the original textures

## What we should do
We should use a max of 8192 × 8192 for atlasses which should be compatible with most GPU's.

After we upscale texture 4x we should save them temporarily as PNG's
Then convert these single textures to BC7 using BC7ENC
Cache it and prefix with up_
We should rewrite the AI texture path to load up the BC7 with SDL3
The texture atlas system should still work because it also works with the single textures we already have
We need to do the same with the original textures so we can use BC7 everywhere, original textures should be prefixed with orig_
We have an option in our menu to set it to original or AI upscaled. This option determines which one is used


### Technical information
- The ai upscaler is located in src/photex/render/ai_scale.cpp and has the repeat bug i mentioned. This is not relevant when we convert single textures
- src/photex/render contains most render information
- src/TV/render/terrain_atlas.c has the atlas handling for our terrain
- src/photex/render/texture.c has the caching and writing to PNG part which won't be relevant anymore since we will use bc7enc in our code to convert all textures to BC7 
- The PNG might be relevant for temporarily save upscaled textures which then can be converted using BC7EN
- Use the texture cache location we already have
- Convert on the first load of a level
