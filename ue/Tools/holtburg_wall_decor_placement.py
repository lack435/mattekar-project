"""Measured local audition placements; no retail mesh is an authored input."""
# Origins are bottom-centre points on the wall in absolute UE centimetres.
# The generated kit faces local +Y. These yaws align it to each wall run.
PLACEMENTS = {
    'lifestone': ((3254650, -3460044, 9490), 0),
    'memorial': ((3254857, -3460451, 9482), -45),
    'tankard': ((3255355, -3460671, 9495), 0),
    'noticeboard': ((3255775, -3460521, 9502), 46.57),
    'wayfarer': ((3256594, -3459880, 9510), 90),
    # The north room opens through y=-3459150; its solid back wall is y=-3458550.
    'hunt': ((3256205, -3458553, 9515), 180),
    'house_notice': ((3255720, -3459156, 9550), 180),
    'torch': ((3256596, -3459770, 9550), 90),
    'torch_partition': ((3255550, -3460100, 9560), 180),
    'torch_stair_hall': ((3255960, -3458550, 9560), 180),
    'shelf': ((3256053, -3458890, 9555), -90),
}
PLACEMENT_ASSETS = {'torch_partition': 'torch', 'torch_stair_hall': 'torch'}
ROOM_CENTER = (3255345, -3460387.5, 9555)
ROOM_CENTERS = {
    'torch_stair_hall': (3255550, -3458630, 9555),
    'wayfarer': (3256200, -3459600, 9850),
    'hunt': (3256325, -3458850, 9555),
    'house_notice': (3255550, -3459600, 9555),
    'torch': (3256200, -3459600, 9850),
    'shelf': (3256325, -3458850, 9555),
}

# Final accepted mounting depths, measured against the actual camera-query walls.
# Permanent import uses these values directly; it never guesses from a live ray.
MOUNTS = {
    'lifestone': (3254650, -3460049.839444, 9490),
    'memorial': (3254854.615782, -3460453.384218, 9482),
    'tankard': (3255355, -3460675.132701, 9495),
    'noticeboard': (3255777.410027, -3460523.281441, 9502),
    'wayfarer': (3256600.125985, -3459880, 9510),
    'hunt': (3256205, -3458550.848308, 9515),
    'house_notice': (3255720, -3459150.899997, 9550),
    'torch': (3256600.125987, -3459770, 9550),
    'torch_partition': (3255550, -3460099.932683, 9560),
    'torch_stair_hall': (3255960, -3458549.8385, 9560),
    'shelf': (3256049.953441, -3458890, 9555),
}
