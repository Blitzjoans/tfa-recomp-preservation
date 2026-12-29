#pragma once
// HD movies: upscaled versions of the game's movies, shown over its picture while it plays them
// (hd_movies.cpp has the long form). TF_HD_MOVIES=<folder> ("movies_hd"), TF_FFMPEG=<ffmpeg.exe>.

#include <cstdint>
#include <string>

class PS2Runtime;
struct Texture; // (raylib.h's)
struct Rectangle;

namespace hd_movies
{
    // From the movie stream's creation and destruction (overrides.cpp, the game thread).
    void movieStarted(PS2Runtime &runtime, const std::string &name);
    void movieEnded();
    // Once a window frame, over the game's picture (main.cpp).
    void draw(PS2Runtime &runtime);
    bool playing();
    // The movie's name under FMV without its extension ("CG/EP01/N1_1"), and its upscaled file.
    std::string movieKey(std::string name);
    // The same by the 60 Hz copy's name, for what goes by which film it is: the European disc has each film twice, "NATARI" and,
    // for its 50 Hz mode, "PATARI".
    std::string filmKey(std::string key);
    std::string fileFor(const std::string &key);
    // (TODO 341 (4)) The shape a movie is shown at, width / height of its picture (the band of rows the game shows,
    // overrides.cpp createFmvStream): the movies are MPEG-2 at 640x384 with square-pixel pictures - the films, the
    // attract film and the logos 640x360 between 12-row black bars (16:9), the Atari logo the whole 640x384 (5:3) - which
    // the PS2's 4:3 TV showed a little narrower (1.66:1 and 1.56:1). By default the shape they were made at;
    // TF_MOVIE_SHAPE=ps2: the PS2's. An HD copy is drawn at this shape too, whatever its file's own (the reforged films
    // are 1536x1082, 1.42:1 - shown at that, every cutscene came out about a fifth too narrow).
    float movieShape(const std::string &key);
    bool movieShapeAsPs2();
    // (TODO 341, the follow-up) The shape the playing movie's band is shown at now (overrides.cpp, each game frame while
    // it plays: its own, 16:9 or the window's - F1 Display "Menus and movies"): the HD copy is drawn over that rectangle.
    void setShownShape(float widthOverHeight);
    // A movie's own picture covered the window's last drawing: the game's is under it, unseen.
    bool covers();
    // The playing film's pictures drawn by the window itself (TF_MOVIE_DIRECT=1; the Android build's default, =0: off): each
    // picture as the decoder serves it (nr_movie.cpp, the game's thread), over the rectangle the game's own has. On a phone
    // (Adreno 829) the films came out black with their sound right, the level previews inside the HQ and the menus fine, and no
    // PC showed it; this way needs neither the game's 1024 x 512 texture of each picture nor its frame. Not the previews'.
    void gamePicture(const uint8_t *rgba, uint32_t width, uint32_t height);
    void gamePictureDrawn(); // (a frame of the game draws the picture: nr_movie.cpp's texture made)
    // A film's picture at its place in the window: through the CRT filter when it is on (nr_crt.h), as the game's; `lines`: the
    // console's under it. The window's thread, in a build with ImGui (film_player.cpp's too).
    void showPicture(const ::Texture &texture, const ::Rectangle &from, const ::Rectangle &to, int lines);
    bool pictureWaiting();   // (a picture the window has not drawn for some time: nr_present.cpp's pacer)
}
