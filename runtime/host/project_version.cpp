// See project_version.h. Its own file so that a new version recompiles one source.
#include "project_version.h"

#if !defined(CZ_PROJECT_VERSION) || !defined(CZ_PROJECT_BUILD)
#error "CMakeLists.txt defines CZ_PROJECT_VERSION and CZ_PROJECT_BUILD for this file"
#endif

const char* ProjectName()    { return "Case Zero Recomp Forward"; }
const char* ProjectVersion() { return CZ_PROJECT_VERSION; }
const char* ProjectBuild()   { return CZ_PROJECT_BUILD; }
