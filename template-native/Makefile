TARGET	:=	TemplateNativeApp
# The name on the Wii U Menu.
TITLE	:=	TemplateNativeApp
AUTHOR	:=	handyandy87
# The Biscotti core's components the app links, from the engine's core.cmake: app input audio media
# net screen draw2d. Each brings the ones it needs. NOTICE describes these.
BISCOTTI_COMPONENTS	:=	app input screen draw2d

# What the public repo gets on top of the files every export takes.
EXPORT_FILES	:=	docs

# The engine release the app builds against. A published copy of the app carries it as a git
# submodule in biscotti/ at this tag.
BISCOTTI_URL	:=	https://github.com/handyandy87/Biscotti.git
BISCOTTI_TAG	:=	v0.2.4

# WIIU is the folder that holds mk/, and BISCOTTI the engine's.
TOPDIR	?=	$(CURDIR)
WIIU	:=	$(TOPDIR)
BISCOTTI	:=	$(TOPDIR)/..
include $(WIIU)/mk/nativeapp.mk
