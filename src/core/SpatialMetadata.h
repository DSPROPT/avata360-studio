#pragma once
#include <string>

namespace a360 {

// Injects Google Spatial Media v1 (uuid RDF/XML) box into the first video trak
// so YouTube, VLC, and VR players immediately recognize the MP4 as 360° equirectangular.
// Works cleanly on files >4GB as well (handles both stco and co64, and moov-before-mdat faststart).
bool injectSpherical360Metadata(const std::string& inMp4Path, const std::string& outMp4Path,
                                std::string* errOut = nullptr);

} // namespace a360
