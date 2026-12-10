# @name Reloj Py
#
# A loop of its own: the clock (time.localtime()) in big digits, drawn
# again only when the second changes; aos.frame() shows it and waits for the
# next frame meanwhile, so the loop costs nothing between seconds.
import aos
import time

DIAS = ("LUNES", "MARTES", "MIERCOLES", "JUEVES", "VIERNES", "SABADO", "DOMINGO")
before = None
while True:
    t = time.localtime()
    if t[5] != before:
        before = t[5]
        aos.clear(0x0B0F14)
        hm = "%02d:%02d" % (t[3], t[4])
        aos.text((aos.W - aos.textw(hm, 6)) // 2, 70, hm, 0xF4EFE6, 6)
        # the seconds as a bar that fills
        aos.rect(22, 130, 140, 6, 0x1E2A38)
        aos.rect(22, 130, t[5] * 140 // 59, 6, 0xFFD43B)
        fecha = "%s %d/%d" % (DIAS[t[6]], t[2], t[1])
        aos.text((aos.W - aos.textw(fecha, 2)) // 2, 152, fecha, 0x4B8BBE, 2)
    aos.frame()
