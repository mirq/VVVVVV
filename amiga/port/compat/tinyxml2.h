/* Stub: the port has no XML. Just enough for files that only declare/hold a document. */
#ifndef TINYXML2_STUB_H
#define TINYXML2_STUB_H
namespace tinyxml2 {
class XMLDocument { public: bool Error() const { return false; } const char* ErrorStr() const { return ""; } };
class XMLElement {};
class XMLHandle {};
}
#endif
