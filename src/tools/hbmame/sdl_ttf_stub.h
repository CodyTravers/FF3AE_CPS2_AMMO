/* Local build aid: the SDL2_ttf 2.22 declarations MAME's font_sdl.cpp uses (the system has the runtime library
   libSDL2_ttf-2.0.so.0 but not its development header). */
#ifndef SDL_TTF_H_
#define SDL_TTF_H_
#include <SDL2/SDL.h>
#ifdef __cplusplus
extern "C" {
#endif
#define SDL_TTF_MAJOR_VERSION 2
#define SDL_TTF_MINOR_VERSION 22
#define SDL_TTF_PATCHLEVEL 0
#define TTF_MAJOR_VERSION SDL_TTF_MAJOR_VERSION
#define TTF_MINOR_VERSION SDL_TTF_MINOR_VERSION
#define TTF_PATCHLEVEL SDL_TTF_PATCHLEVEL
#define TTF_STYLE_NORMAL 0x00
#define TTF_STYLE_BOLD 0x01
#define TTF_STYLE_ITALIC 0x02
#define TTF_STYLE_UNDERLINE 0x04
#define TTF_STYLE_STRIKETHROUGH 0x08
typedef struct _TTF_Font TTF_Font;
extern DECLSPEC int SDLCALL TTF_Init(void);
extern DECLSPEC void SDLCALL TTF_Quit(void);
extern DECLSPEC TTF_Font * SDLCALL TTF_OpenFontIndex(const char *file, int ptsize, long index);
extern DECLSPEC void SDLCALL TTF_CloseFont(TTF_Font *font);
extern DECLSPEC void SDLCALL TTF_SetFontStyle(TTF_Font *font, int style);
extern DECLSPEC int SDLCALL TTF_FontLineSkip(const TTF_Font *font);
extern DECLSPEC SDL_Surface * SDLCALL TTF_RenderUTF8_Solid(TTF_Font *font, const char *text, SDL_Color fg);
#define TTF_GetError SDL_GetError
#ifdef __cplusplus
}
#endif
#endif
