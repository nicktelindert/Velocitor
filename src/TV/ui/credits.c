/* The original credits text, transcribed from the 1995 GAME.EXE string
   table. Beta tester entries keep the original name^call-sign pair that the
   renderer splits into the two columns of the original screen. */
#include "credits.h"

const char *const tv_credits_lines[] = {
    "Terminal Velocity",
    "",
    "Conceived, Designed, and Programmed by",
    "Mark Randel",
    "",
    "Music and Sound Effects by",
    "Kyle Richards",
    "",
    "Original Artwork and Animations by",
    "Karl Hagood",
    "Drew Haworth",
    "Brad Heitmeyer",
    "Mark Humphrey",
    "Ray Rodriguez",
    "Terry Simmons",
    "",
    "Creative Coordinator",
    "Joseph Selinske",
    "",
    "Biz/Resident Psychologist",
    "Brett Combs",
    "",
    "Modem/Network Transport Layer",
    "Mark Dochtermann",
    "",
    "Additional Art",
    "James Storey",
    "Stephen Hornback",
    "",
    "Manual Design",
    "Robert M. Atkins",
    "",
    "Co-produced by",
    "Tom Hall at 3D Realms",
    "",
    "Special Thanks to:",
    "George Broussard",
    "Scott Miller",
    "Gaither Simmons",
    "Ron and Geoff",
    "",
    "Beta Testers",
    "Test Pilot^Call Sign",
    "Todd Aubin^Sly Fox",
    "Mike Bartelt^Sandman",
    "Wayne Benner^TygerHawk",
    "Neil Bonner^T-Rex",
    "Glenn Brensinger^Doc Shadow",
    "Michael Callahan^Bogie",
    "Daniel Creeron^Cupelix",
    "Jason Ewasiuk^Arch Mage",
    "Erik Harris^Leviathan",
    "Ken Heckbert^Islander",
    "John Howard^Howard",
    "Terry Herrin^Deathstar",
    "Greg Hively^DocNsanE",
    "Doug Howell^Flash",
    "Lee Jackson^Fnord",
    "Dennis Kurek^Techlord",
    "Hank Leukart^Covox/Baxter",
    "Ken Mayer^Hirsch",
    "Jeff Rausch^Phoenix",
    "Kelly Rogers^Angel",
    "Joe Siegler^Dopefish",
    "",
    "Terminal Velocity (c) 1995 Terminal Reality, Inc.",
};

const size_t tv_credits_line_count = sizeof(tv_credits_lines) / sizeof(*tv_credits_lines);

const double tv_credits_scroll_speed = 14.0;

double tv_credits_scroll_end(void)
{
    return (double)tv_credits_line_count * TV_CREDITS_LINE_GAP + 200;
}
