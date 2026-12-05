/*
 * This file is part of the DXX-Rebirth project <https://github.com/dxx-rebirth/dxx-rebirth/>.
 * It is copyright by its individual contributors, as recorded in the
 * project's Git history.  See COPYING.txt at the top level for license
 * terms and a link to the Git history.
 */
/*
 * Headless movie support.  A dedicated server never plays a movie, so every
 * request reports that the movie was skipped.  The decoder library is not
 * built.
 */

#include <memory>
#include "movie.h"
#include "titles.h"

namespace dsx {

movie_play_status PlayMovie(const std::span<const char>, const char *, const play_movie_warn_missing)
{
	return movie_play_status::skipped;
}

void show_titles()
{
}

void do_briefing_screens(const d_fname &, int)
{
}

void do_end_briefing_screens(const d_fname &)
{
}

#if DXX_BUILD_DESCENT == 2
int intro_played;

BuiltinMovies::BuiltinMovies() = default;

LoadedMovie::~LoadedMovie() = default;

std::unique_ptr<BuiltinMovies> init_movies()
{
	return {};
}

std::unique_ptr<LoadedMovieWithResolution> init_extra_robot_movie(const char *)
{
	return {};
}
#endif

}
