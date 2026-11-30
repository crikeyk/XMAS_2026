POV WAND - HOW TO CHANGE WHAT IT SHOWS
======================================
This is the CircuitPython image. A cane running the normal firmware shows a
drive called CANDYCANE instead, and its guide is the README on that drive.

Plug the cane into your computer. A drive called CIRCUITPY appears.

1. CHANGE THE WORDS
   Open message.txt in Notepad, type your words, save.
     - One line  -> big letters.
     - Two lines -> two rows of smaller letters.
     - Letters A-Z, numbers, and  ! ? . , : ' ( ) + - / = * _  work.
       A  ~  draws a little heart.
   The cane restarts on its own. Put it down and keep it still for a second
   while it starts, then pick it up and wave it left-and-right.
   Wave briskly. A slow wave does not turn into a steady picture.

2. SHOW A PICTURE INSTEAD
   Open image.bmp in Paint. Draw with BLACK on the white background.
   (blank_template.bmp is an empty canvas. In Paint, use
   View > Zoom in a lot, or draw with the pencil tool.)
   Save as "Monochrome Bitmap" (or 24-bit Bitmap) with the SAME name, image.bmp.
   The picture is scaled onto the 20 LEDs. It can be as wide as you like.
   Then open settings.txt and set   SHOW = image   (or   SHOW = both ).

3. IT GOES TO SLEEP
   Put the cane down. On battery the rail drops after a few seconds.
   Pick it up, or give it a small shake, and it wakes.
   USB power holds the rail up, so unplug it to see the lights go out.
   To leave it always on, open settings.txt and set   SLEEP = no.

4. IF SOMETHING IS WRONG
   - The bottom LED blinks once every 2 seconds when the cane is idle.
   - If it blinks TWICE, one of your files has a problem. Open settings.txt,
     message.txt, or image.bmp and check them.
   - Words backwards?  Change SIGN = 1 to SIGN = -1 in settings.txt.
   - Upside down?      Set FLIP_VERTICAL = yes.
   - Still mirrored?   AXIS is in settings.txt on this image. -x is the
     direction measured for this board.
