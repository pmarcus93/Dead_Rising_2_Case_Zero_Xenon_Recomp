// What this build calls itself. The number comes from the VERSION file at the repository
// root, which the packaging scripts read too, so the launcher, the log and the archive
// cannot disagree about which release a player has.
#pragma once

// "Case Zero Recomp Forward"
const char* ProjectName();

// The release number, "1.2.0". A build between releases carries the number it is heading for.
const char* ProjectVersion();

// Exactly which source this is: `git describe` at configure time. The tag alone at a
// release ("v1.2.0"), the nearest tag plus distance and hash between them, "-dirty" with
// uncommitted changes, or "v<VERSION>-nogit" when git cannot answer (a source archive).
const char* ProjectBuild();
