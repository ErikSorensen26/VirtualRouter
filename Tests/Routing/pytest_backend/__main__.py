import sys

from .container import hand_off

hand_off(sys.argv[1:])

from .backend import main

raise SystemExit(main())
