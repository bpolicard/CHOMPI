#pragma once
/** LOOPER: layers. Each engine can play two sample banks at once ("layers"), sharing
 *  its 8 voices. A note's layer travels in its key id: layer-2 notes reach the engine
 *  with kLayerKeyOffset added, so the engine knows which bank and settings to play
 *  them with, and the same key on two layers is two separate voices. */
constexpr int kNumLayers      = 2;
constexpr int kLayerKeyOffset = 1000;

static inline int LayerOfKey(int key) { return key >= kLayerKeyOffset ? 1 : 0; }
static inline int BaseKey(int key) { return key >= kLayerKeyOffset ? key - kLayerKeyOffset : key; }