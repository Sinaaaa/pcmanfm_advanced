NULL=

SUBDIRS=ui

man_MANS=pcmanfm.1

desktopdir=$(datadir)/applications
desktop_in_files= \
	pcmanfm.desktop.in \
	pcmanfm-desktop-pref.desktop.in \
	$(NULL)
desktop_DATA = $(desktop_in_files:.desktop.in=.desktop)
@INTLTOOL_DESKTOP_RULE@

defconfdir=$(sysconfdir)/xdg/pcmanfm/default
defconf_DATA = \
	pcmanfm.conf \
	$(NULL)

# The same file below share/pcmanfm, where the first run of
# the default profile seeds ~/.config/pcmanfm_a/default/
# pcmanfm.conf from it (seed_default_profile in
# src/app-config.c). The sysconfdir copy above stays as the
# system-wide layer under it.
seedconfdir=$(datadir)/pcmanfm
seedconf_DATA = pcmanfm.conf

EXTRA_DIST= \
	$(desktop_in_files) \
	$(desktop_DATA) \
	$(defconf_DATA) \
	$(NULL)
