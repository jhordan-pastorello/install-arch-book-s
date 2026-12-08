import sys, time
sys.path.insert(0, "/home/jhordanpastorello/Projetos/book-s-fingerprint")
exec(open("/home/jhordanpastorello/Projetos/book-s-fingerprint/wait_finger.py").read().split("VARIANTS =")[0])
def streaks(img):
    # pixels muito diferentes dos vizinhos de cima e de baixo, mas parecidos com os laterais
    n = 0
    for y in range(1, H - 1):
        for x in range(W):
            v = img[y*W+x]; u = img[(y-1)*W+x]; d = img[(y+1)*W+x]
            if abs(v - u) > 40 and abs(v - d) > 40 and (v - u) * (v - d) > 0:
                n += 1
    return n
t0 = time.time()
while time.time() - t0 < 300:
    arm()
    if not any((time.sleep(0.015) or c.irq() == "1") for _ in range(30)):
        continue
    time.sleep(0.2)
    for sp in (2_000_000, 1_000_000, 500_000, 4_000_000, 2_000_000):
        c.s.speed = sp
        i = cap((0x4d, 0), (0x08, 0x25))
        png(f"/tmp/sp_{sp}.png", i)
        print(sp, "mean %.0f" % (sum(i) / len(i)), "streak px", streaks(i), flush=True)
    break
