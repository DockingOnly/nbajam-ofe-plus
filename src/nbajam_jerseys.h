// Names and numbers on the jerseys of teams numbered 67 and up.
//
// The name and number on a player's jersey are drawn from three sets of assets, each named
// after the team's ID: jersey_font_<team>_<n> (genbigs/jersey_font_big.ast), font_<team>_<n>
// (render_font_placement) and team_remap_<team>_<kit> (render_recolouring). The game has them
// for teams 0-66 only, so a team a mod numbers 67 or more played with blank jerseys. Such a team
// now uses the sets of its RenderAssetID, the team whose uniforms it wears (or of its AssetID
// if that is past 66 too). Teams 0-66 are unchanged. POST_LAUNCH_ROADMAP.md, 8c.

#pragma once

namespace rex {
class Runtime;
}

namespace nbajam {

// From OnPostSetup, after OverlayGameDrive and before the game runs: reads the team table of
// the bounce.db the game will read (a mod's, else the game's) and logs the teams it remaps.
void LoadJerseySets(rex::Runtime* runtime);

}  // namespace nbajam
