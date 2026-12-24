# Home: an app on figOS's API (figos.h) and nothing else.
idf_component_register(SRCS "home.c" "home_icon.c" INCLUDE_DIRS "." REQUIRES figos)
