TARGET	:=	TemplateWebApp
# The name on the Wii U Menu.
TITLE	:=	TemplateWebApp
AUTHOR	:=	handyandy87
# The FFmpeg codecs the app registers, from the engine's deps/ffmpeg-sets.txt. NOTICE describes
# the same set.
FFMPEG_SET	:=	web

# The engine release the app builds against. A published copy of the app carries it as a git
# submodule in biscotti/ at this tag.
BISCOTTI_URL	:=	https://github.com/handyandy87/Biscotti.git
BISCOTTI_TAG	:=	v0.1.0

# WIIU is the folder that holds mk/, and BISCOTTI the engine's.
TOPDIR	?=	$(CURDIR)
WIIU	:=	$(TOPDIR)
BISCOTTI	:=	$(TOPDIR)/..
include $(WIIU)/mk/webapp.mk
