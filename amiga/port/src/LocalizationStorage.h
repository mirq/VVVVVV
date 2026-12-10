/* Port replacement: English only, no translation storage (no tinyxml2/hashmap). */
#ifndef LOCALIZATIONSTORAGE_H
#define LOCALIZATIONSTORAGE_H
#include <stdint.h>
#include <string>
#include <vector>
#include "Localization.h"
namespace loc
{
struct TextOverflow
{
    std::string lang;
    const char* text;
    unsigned short max_w, max_h;
    unsigned short max_w_px, max_h_px;
    bool multiline;
    uint32_t flags;
};
extern std::vector<TextOverflow> text_overflows;
unsigned char form_for_count(int n);
void unloadtext_custom(void);
void resettext(bool final_shutdown);
void loadtext(bool check_max);
void loadtext_custom(const char* custom_path);
void loadlanguagelist(void);
}
#endif
